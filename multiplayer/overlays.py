"""Generate MP v1.0.0 overlays from the verified US disc archives."""

import ctypes
import hashlib
import json
from pathlib import Path
import struct

HERE = Path(__file__).resolve().parent
BLOCK = 65536


def _decode(stream, offset, size, expected, unpack, cancel):
    if not (0 < size <= 4 * 1024 ** 2 and 0 < expected <= 4 * 1024 ** 2):
        raise ValueError("Invalid multiplayer archive record size")
    stream.seek(offset)
    data = stream.read(size)
    result = bytearray()
    pos = 0
    while len(result) < expected:
        cancel()
        if pos + 4 > len(data):
            raise ValueError("Truncated multiplayer archive record")
        count, = struct.unpack_from(">I", data, pos)
        pos += 4
        length = min(BLOCK, expected - len(result))
        output = ctypes.create_string_buffer(length)
        if not (0 < count <= len(data) - pos and unpack(data[pos:pos + count], count, output, length)):
            raise ValueError("Could not decode multiplayer archive block")
        result.extend(output.raw)
        pos += (count + 3) & ~3
    if pos != size or len(data) != size:
        raise ValueError("Multiplayer archive block size mismatch")
    return result


def _pack(data):
    # Arch02 stores edited blocks uncompressed, padded to a 4-byte boundary.
    result = bytearray()
    for start in range(0, len(data), BLOCK):
        block = data[start:start + BLOCK]
        result.extend(struct.pack(">I", 0xf0000000 | len(block)))
        result.extend(block)
        result.extend(bytes(-len(block) % 4))
    return result


def _moves(original, edits):
    # All offsets refer to the unedited member, including copy sources.
    result = bytearray()
    cursor = 0
    for start, end, value in edits:
        if not cursor <= start <= end <= len(original):
            raise ValueError("Invalid multiplayer move edit")
        result.extend(original[cursor:start])
        if isinstance(value, list):
            pos, length = value
            if not 0 <= pos < pos + length <= len(original):
                raise ValueError("Invalid multiplayer move source")
            result.extend(original[pos:pos + length])
        else:
            if len(value) > 64:
                raise ValueError("Invalid multiplayer move constant")
            result.extend(bytes.fromhex(value))
        cursor = end
    result.extend(original[cursor:])
    return result


def _reaction(data, pos, curves):
    # Retime 25 tracks from the first ten frames of the retail reaction.
    # Three groups return to rest at different times. Positions are 16.16.
    frames = [struct.unpack_from(">25H", data, pos + 50 * i) for i in range(-1, 10)]
    for frame, times in enumerate(zip(*curves, strict=True)):
        for track in range(25):
            group = 1 if track in (9, 12, 13, 14) else 2 if 15 <= track <= 20 else 0
            index, fraction = divmod(times[group], 65536)
            a, b = frames[index][track], frames[index + 1][track]
            value = round(a + (b - a) * fraction / 65536)
            struct.pack_into(">H", data, pos + frame * 50 + track * 2, value)


def _scanner(data, pos):
    # Change the scanner color and place the legend and caption on the timeline.
    data[pos + 16449:pos + 16452] = bytes.fromhex("062f43")
    data[pos + 16529:pos + 16535] = b"062f43"
    timeline = (bytes.fromhex("910626050033001c46a1e280") + b"legend\0" +
                bytes.fromhex("920626060033001c46a28500") + b"caption\0" +
                b"@\0" * 30 + struct.pack("<HI", 0x33f, 596) + data[pos + 17737:pos + 17749])
    data[pos + 17049:pos + 17750] = timeline.ljust(701, b"\0")


def _fit_vertices(vertices, stride, changes):
    # Apply the author's offsets to the *bits* of the three floats. Reusing
    # edits at coincident positions keeps duplicated seams and shadows aligned.
    edits = {}
    for offset, dx, dy, dz in changes:
        if not 0 <= offset <= len(vertices) - 12:
            raise ValueError("Invalid multiplayer vertex offset")
        x, y, z = struct.unpack_from(">3I", vertices, offset)
        edits[bytes(vertices[offset:offset + 12])] = struct.pack(">3I", x + dx, y + dy, z + dz)
    for base in range(0, len(vertices), stride):
        for offset in range(base, base + (36 if stride == 64 else 12), 12):
            match = edits.get(bytes(vertices[offset:offset + 12]))
            if match is not None:
                vertices[offset:offset + 12] = match


def _hand_shadow(vertices, indices):
    # Each face emits three cyclic copies of the triangle. Each directed
    # edge connects to the copy for its reverse edge on the adjacent face.
    points = [vertices[i:i + 44] for i in range(0, len(vertices), 44)]
    corners = [points[i] for i, in struct.iter_unpack(">H", indices)]
    shadow = bytearray()
    edges = {}
    for i in range(0, len(corners), 3):
        a, b, c = corners[i:i + 3]
        for j in range(i, i + 3):
            edges[bytes(a[:12]), bytes(b[:12])] = j
            for start, end in ((0, 12), (36, 40), (40, 44)):
                shadow.extend(a[start:end] + b[start:end] + c[start:end])
            shadow.extend(bytes(4))
            a, b, c = b, c, a
    triangles = bytearray()
    for i in range(0, len(corners), 3):
        triangles.extend(struct.pack(">3H", i, i + 1, i + 2))
        for j, k in ((i, i + 1), (i + 1, i + 2), (i + 2, i)):
            other = edges[bytes(corners[k][:12]), bytes(corners[j][:12])]
            triangles.extend(struct.pack(">3H", j, other, k))
    return shadow, triangles


def _rebuild_mesh(rioter: bytes, scu1: bytes, recipe: dict) -> bytes:
    if (hashlib.sha256(rioter).hexdigest() != "8218d7fe54022c57180cf5feef3f59dd22fe6b943c3f399767d56367115994fd"
            or hashlib.sha256(scu1).hexdigest() != "e531027a169f3b8121ded09e5da5f4f30ab29de9166d90153d42a48d6fea51e1"):
        raise ValueError("Unsupported multiplayer character meshes")

    hands = bytearray(scu1[197356:281220])
    faces = scu1[636416:655280]
    _fit_vertices(hands, 44, recipe["hands"])
    for index, delta in recipe["weights"]:
        if not 0 <= index < len(hands) // 44:
            raise ValueError("Invalid multiplayer skin weight index")
        base = 44 * index
        bone = hands[base + 43]
        first = bone - 3 if bone in (5, 6, 12, 13) else bone
        weight = hands[base + 37] + delta
        hands[base + 37:base + 39] = bytes((weight, 255 - weight))
        hands[base + 42:base + 44] = bytes((first, first + 3))
    shadow, shadow_faces = _hand_shadow(hands, faces)

    # The retail mesh has twelve draw records. Repack the vertex and index
    # buffers in order, aligning each draw to its vertex stride.
    header = bytearray(rioter[:140])
    trailer = bytearray(rioter[-520:])
    vertices, indices = bytearray(), bytearray()
    for draw in range(12):
        record = 88 + 36 * draw
        count, start, base, triangles = struct.unpack_from(">4I", trailer, record + 4)
        stride = 44 if trailer[record + 35] else 64
        if draw == 3:
            points, faces_data = hands, faces
        elif draw == 4:
            points, faces_data = shadow, shadow_faces
        else:
            v = 140 + base * stride
            f = 586616 + start * 2
            points = bytearray(rioter[v:v + count * stride])
            faces_data = rioter[f:f + triangles * 6]
            if draw in (5, 6):
                _fit_vertices(points, stride, recipe["sleeves" if draw == 5 else "sleeve_shadows"])
        vertices.extend(bytes(-len(vertices) % stride))
        struct.pack_into(">4I", trailer, record + 4, len(points) // stride,
                         len(indices) // 2, len(vertices) // stride, len(faces_data) // 6)
        vertices.extend(points)
        indices.extend(faces_data)

    # Preserve the original alignment of subsequent bundle members.
    vertices.extend(bytes((len(rioter) - len(header) - len(vertices) - len(indices) - len(trailer)) % 65536))
    struct.pack_into(">I", header, 24, len(vertices) + len(indices))
    struct.pack_into(">2I", header, 132, len(vertices), len(indices))
    return bytes(header + vertices + indices + trailer)


def generate(name, source, cancel):
    """Read only the affected records. The launcher verifies input and output hashes."""
    edits = json.loads((HERE / "overlay_edits.json").read_bytes())
    unpack = ctypes.CDLL(str(HERE / "Arch02.dll")).DecodeBlock
    unpack.argtypes = (ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t)
    header_size, records = {"moves": (83556, edits["moves"]), "hands": (4884, edits["maps"])}[name]
    with source.open("rb") as stream:
        header = bytearray(stream.read(header_size))
        if len(header) != header_size:
            raise ValueError("Truncated multiplayer archive header")
        magic, version, strings, dirs, count = struct.unpack_from(">5I", header)
        if (magic, version) != (0x5241544c, 3) or 48 + strings + 32 * count + 16 * dirs != header_size:
            raise ValueError("Unsupported multiplayer archive header")
        ranges = [[0, header_size, header]]
        mesh = None
        delta = 0
        for index in range(count):
            entry = 48 + strings + index * 32 + 4
            offset, packed, size = struct.unpack_from(">3Q", header, entry)
            if offset:
                struct.pack_into(">Q", header, entry, offset + delta)
            if str(index) not in records:
                continue
            record = records[str(index)]
            before = delta
            if name == "moves":
                data = _moves(_decode(stream, offset, packed, size, unpack, cancel), record)
                output = _pack(data)
                # The database and animation tree occupy one contiguous range.
                if ranges[-1][1] == offset:
                    ranges[-1][1] += packed
                    ranges[-1][2].extend(output)
                else:
                    ranges.append([offset, offset + packed, output])
                delta += len(output) - packed
                size = len(data)
            else:
                # Each multiplayer bundle contains the same three resources at
                # different block boundaries. Keep all surrounding bytes intact.
                for part, (relative, length, blocks, pos) in enumerate(record):
                    start = offset + relative
                    data = _decode(stream, start, length, blocks * BLOCK, unpack, cancel)
                    if part == 0:
                        _reaction(data, pos, edits["curves"])
                    elif part == 1:
                        _scanner(data, pos)
                    else:
                        end = pos + 673284
                        if mesh is None:
                            # SCU1 follows the rioter in Barge, sharing its last block.
                            tail = _decode(stream, start + length, edits["scu_bytes"], 11 * BLOCK, unpack, cancel)
                            scu = (data[end + 8:] + tail)[:701616]
                            mesh = _rebuild_mesh(data[pos:end], scu, edits["mesh"])
                        struct.pack_into(">I", data, pos - 4, len(mesh))
                        data[pos:end] = mesh
                    output = _pack(data)
                    ranges.append([start, start + length, output])
                    delta += len(output) - length
                    size += len(data) - blocks * BLOCK
            struct.pack_into(">2Q", header, entry + 8, packed + delta - before, size)
    return b"".join(struct.pack(">3I", a, b, len(data)) + data for a, b, data in ranges)
