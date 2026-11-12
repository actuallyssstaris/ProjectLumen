#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"

using namespace memdbg;

TEST_MAIN({
  FakeMemory memory;
  memory.map(0x1000, {1, 2, 3, 4});
  uint16_t value = 0;
  CHECK(memory.read(0x1001, &value, 2) && value == 0x0302);
  CHECK(!memory.read(0x1003, &value, 2)); /* runs past the block */
  const uint8_t nine = 9;
  CHECK(memory.write(0x1000, &nine, 1) && memory.regions().size() == 1);
  CHECK(memory.read(0x1000, &value, 1) && (value & 0xff) == 9);
  CHECK(value_size(ValueType::F64) == 8 && value_size(ValueType::Utf8) == 0);
})
