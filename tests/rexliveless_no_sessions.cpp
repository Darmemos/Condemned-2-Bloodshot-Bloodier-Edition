// These standalone backend tests have no in-game session registry.
#include <cstdint>
namespace rexglue_guide::sessions {
uint64_t AbsentThrough() { return 0; }
}
