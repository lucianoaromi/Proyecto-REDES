#pragma once
#include <stddef.h>

namespace CsvSpiffs {
enum class State { Missing, Present, Error };
struct Entry {
  State state;
  size_t bytes;
};

Entry inspect(const char *path);
bool createExclusive(const char *path);
}
