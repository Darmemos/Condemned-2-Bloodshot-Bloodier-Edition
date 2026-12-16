"""Read the original bandage/character database contract; never patch game data."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

from read_default_bindings import bindings


def inspect(database, image):
    data = database.read_bytes()
    checked = bindings(data)  # Existing bounded parser checks every record and EOF.
    raw = image.read_bytes()
    image_sha256 = hashlib.sha256(raw).hexdigest()
    assert image_sha256 == 'cedcb0a3b43384603280ed4c72642b346334525b3b3d95892f1b05526eaad748', 'expected checked TU0x201 image'
    assert struct.unpack_from('<II', raw) == (0x82000000, 0x821792C0)
    fold = raw[0x91838:0x91938]
    assert len(fold) == 256

    def hashed(name):
        value = 0
        for byte in name.encode('ascii'):
            value = (value * 919 + fold[byte]) & 0xFFFFFFFF
        return value

    assert hashed('Socket') == 0x5D82629B
    assert hashed('DeleteOnDeath') == 0x6744146A
    fields = {hashed(name): name for name in (
        'Socket', 'model', 'Materials', 'DetachOnDeath', 'DeleteOnDeath',
        'DetachWhenHit', 'DetachWhenShot', 'HeadPieces', 'NeckPieces',
        'ModelFile', 'DefaultAttachment', 'SocketSet', 'SeverBody', 'Sockets')}
    word = lambda offset, count: struct.unpack_from('>' + str(count) + 'I', data, offset)
    _, _, strings_size, category_count, _, _, attribute_count = word(0, 7)
    attribute_start = 28 + strings_size
    cursor = attribute_start + attribute_count * 8 + 4

    def string(offset):
        assert 0 <= offset < strings_size
        start = 28 + offset
        return data[start:data.index(b'\0', start, 28 + strings_size)].decode('ascii')

    categories = []
    for category_index in range(category_count):
        category_name, count, _ = word(cursor, 3)
        cursor += 12
        records = []
        for record_index in range(count):
            position = cursor
            name, value_count, count_attrs, index_attrs, _ = word(cursor, 5)
            cursor += 20
            values = word(cursor, value_count)
            cursor += value_count * 4
            attributes = {}
            for index in range(index_attrs, index_attrs + count_attrs):
                key, descriptor = word(attribute_start + index * 8, 2)
                if key not in fields:
                    continue
                kind, count_values, start = descriptor >> 24, descriptor >> 16 & 255, descriptor & 65535
                if kind == 1:
                    result = [bool(values[(start + i) // 32] >> ((start + i) % 32) & 1)
                              for i in range(count_values)]
                else:
                    result = list(values[start:start + count_values])
                    assert len(result) == count_values
                    if kind & 63 == 4:
                        result = [string(value) for value in result]
                    elif kind == 9:
                        result = [f'0x{value:08X}' for value in result]
                    else:
                        raise ValueError(f'Unexpected kind for {fields[key]}: {kind}')
                attributes[fields[key]] = result
            records.append(dict(name=string(name), link=f'0x{category_index:04X}{record_index:04X}',
                                file_offset=f'0x{position:X}', attributes=attributes))
        categories.append(dict(name=string(category_name), records=records))
    assert cursor == len(data)
    attachment = next(r for c in categories if c['name'] == 'Attachment/PropAttachment'
                      for r in c['records'] if r['name'] == 'Thug3_bandage')
    sockets = next(r for c in categories if c['name'] == 'Character/Models/SocketSets'
                   for r in c['records'] if r['name'] == 'BandagedAI_Sockets')
    models = [r for c in categories if c['name'] == 'Character/Models'
              for r in c['records'] if attachment['link'] in r['attributes'].get('DefaultAttachment', [])]
    assert attachment['attributes']['Socket'] == ['head']
    assert attachment['attributes']['DeleteOnDeath'] == [False]
    assert attachment['attributes']['DetachOnDeath'] == [False]
    assert len(models) == 10
    return dict(database_sha256=checked['sha256'], image_sha256=image_sha256,
                categories=checked['categories'], records=checked['records'], eof_checked=True,
                attachment=attachment, socket_set=sockets, character_models=models,
                scope='Offline authored data only; no live object identity or defect reproduction.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('database', type=Path)
    parser.add_argument('image', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = inspect(args.database, args.image)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(f"Checked {result['categories']} categories, {result['records']} records, exact EOF; "
          f"{len(result['character_models'])} character variants reference the separate head attachment.")
