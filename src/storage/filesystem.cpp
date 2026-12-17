#include "openosc/storage/filesystem.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"

namespace openosc {
bool Filesystem::mount(bool count) {
    if (disk_.owner() != MediaOwner::Local) { result_ = FR_NOT_READY; return false; }
    if (mounted_ && !unmount()) return false;
    registerFatDevice(&disk_);
    result_ = f_mount(&fs_, "", 1);
    mounted_ = result_ == FR_OK;
    layoutResult_ = FR_OK;
    if (mounted_ && count) refreshFree();
    return mounted_;
}
bool Filesystem::unmount() {
    // While MSC owns the disk, only its callbacks or its detach path can retry a pending host write.
    if (!mounted_) return disk_.owner() == MediaOwner::Host || disk_.flush();
    result_ = disk_.readOnly() ? FR_OK : f_sync_volume("");
    if (result_ != FR_OK) return false;
    result_ = f_mount(nullptr, "", 0);
    if (result_ == FR_OK) mounted_ = false;
    return result_ == FR_OK;
}
bool Filesystem::prepareDirectories(storage::DirectorySet directories) {
    if (disk_.readOnly()) { result_ = layoutResult_ = FR_WRITE_PROTECTED; return false; }
    layoutResult_ = storage::prepareLayout(directories);
    const bool counted = refreshFree();
    if (layoutResult_ != FR_OK) result_ = layoutResult_;
    return layoutResult_ == FR_OK && counted;
}
bool Filesystem::refreshFree() {
    if (!mounted_) return false;
    DWORD clusters = 0;
    FATFS* fs = nullptr;
    result_ = f_getfree("", &clusters, &fs);
    if (result_ != FR_OK) return false;
    uint64_t bytes = uint64_t(clusters) * fs->csize * disk_.sectorSize();
    if (bytes > uint64_t(disk_.sectorCount()) * disk_.sectorSize()) { result_ = FR_INT_ERR; return false; }
    freeBytes_ = bytes;
    return true;
}
}
