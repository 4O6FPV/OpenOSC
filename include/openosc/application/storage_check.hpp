#pragma once
namespace openosc {
class BlockDevice;
// Only before the first acquisition or after capture and all storage users have stopped.
bool checkApplicationStorage(BlockDevice& disk, bool startup);
}
