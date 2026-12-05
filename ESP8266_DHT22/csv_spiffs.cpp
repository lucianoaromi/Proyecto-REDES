#include "csv_spiffs.h"
#include <spiffs_api.h>

namespace {
// FS no publica errno ni O_EXCL. Usar la instancia que el Core 3.1.2 ya montó.
// Los punteros a miembros son de las clases base: no se convierte el objeto
// global a un subtipo ni se crea un segundo montaje sobre la misma flash.
struct CoreFsAccess : fs::FS { using FS::getImpl; };
struct CoreSpiffsAccess : spiffs_impl::SPIFFSImpl { using SPIFFSImpl::getFs; };

spiffs *mountedSpiffs() {
  auto impl = (SPIFFS.*(&CoreFsAccess::getImpl))();
  auto *backend = static_cast<spiffs_impl::SPIFFSImpl *>(impl.get());
  return (backend->*(&CoreSpiffsAccess::getFs))();
}
}

namespace CsvSpiffs {
Entry inspect(const char *path) {
  spiffs_stat stat;
  const auto result = SPIFFS_stat(mountedSpiffs(), path, &stat);
  if (result == SPIFFS_ERR_NOT_FOUND) return {State::Missing, 0};
  if (result != SPIFFS_OK || stat.type != SPIFFS_TYPE_FILE ||
      strncmp(reinterpret_cast<const char *>(stat.name), path, sizeof(stat.name)) != 0) {
    return {State::Error, 0};
  }
  return {State::Present, stat.size};
}

bool createExclusive(const char *path) {
  spiffs *fs = mountedSpiffs();
  const auto fd = SPIFFS_open(fs, path, SPIFFS_CREAT | SPIFFS_EXCL | SPIFFS_WRONLY, 0);
  return fd >= 0 && SPIFFS_close(fs, fd) == SPIFFS_OK;
}
}
