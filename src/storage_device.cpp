#include <cstdio>
#include "storage_device.h"

static int64_t cb_size(void* handle) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->size();
}

static int cb_seek(void* handle, int64_t pos) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->seek(pos, SEEK_SET) < 0 ? -1 : 0;
}

static int cb_read(void* handle, void* buf, int64_t max, int64_t* nin) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    *nin = dev->read(buf, max);
    return (*nin < 0) ? -1 : 0;
}

static int cb_write(void* handle, const void* buf, int64_t size, int64_t* nout) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    *nout = dev->write(buf, size);
    return (*nout < 0) ? -1 : 0;
}

static int cb_truncate(void* handle, int64_t size) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->truncate(size) ? 0 : -1;
}

MP4IOCallbacks makeMp4Callbacks(IStorageDevice* dev) {
    MP4IOCallbacks callbacks = {0};
    callbacks.size     = cb_size;
    callbacks.seek     = cb_seek;
    callbacks.read     = cb_read;
    callbacks.write    = cb_write;
    callbacks.truncate = cb_truncate;
    return callbacks;
}
