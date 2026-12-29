#include "openosc/ui/settings/view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/board/current.hpp"
#include <cstdio>

#ifndef OPENOSC_VERSION
#define OPENOSC_VERSION "development"
#endif
namespace openosc::ui {
void SettingsView::information(const SettingsMenu &menu, const DeviceInfo &info) {
    breadcrumb(menu);
    if (menu.page() == SettingsPage::About) {
#if defined(OPENOSC_LITE)
        text("OpenOSC LITE " OPENOSC_VERSION, 12, 54, 280, 14);
#else
        text("OpenOSC " OPENOSC_VERSION, 12, 54, 280, 14);
#endif
        text(board::Current::AboutText, 12, 82, 280, 14);
        text("LVGL 9.6.0", 12, 110);
        return;
    }
    char value[96];
    i18n::format<TextId::StorageNor>(value, sizeof value, i18n::Integer(long(info.capacity / 1048576)));
    text(value, 12, 54, 280, 14);
    std::snprintf(value, sizeof value, "JEDEC: %06lX", static_cast<unsigned long>(info.jedec));
    text(value, 12, 80);
    if (!info.storageReady) {
        if (info.norError) {
            text(tr(TextId::StorageNorUnavailable), 12, 104);
            text(info.norError, 12, 128);
        } else {
            i18n::format<TextId::StorageMountFailed>(value, sizeof value, i18n::Integer(info.storageResult));
            text(value, 12, 104);
        }
        return;
    }
    const bool full = !info.storageResult && !info.freeBytes;
    text(tr(full ? TextId::StorageFull : TextId::StorageFatMounted), 12, 104);
    if (info.storageResult) {
        i18n::format<TextId::StorageFreeFailed>(value, sizeof value, i18n::Integer(info.storageResult));
    } else {
        i18n::format<TextId::StorageFree>(value, sizeof value, i18n::Integer(long(info.freeBytes / 1024)));
    }
    text(value, 12, 128);
    if (info.layoutResult) {
        i18n::format<TextId::StorageLayoutFailed>(value, sizeof value, i18n::Integer(info.layoutResult));
        text(value, 12, 152);
    }
}
} // namespace openosc::ui
