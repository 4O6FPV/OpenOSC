#pragma once
#include "openosc/i18n/utf8.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
// What the four keys under the screen do when something other than the instrument's own screen is
// in front: a panel or menu of rows, a field being edited, a confirmation, a calibration, the image
// list or preview, the Remote lock. One description, built from the state the key handlers read
// (ApplicationController::refreshSoftKeys), one renderer (ParameterBar::context); the instrument
// screens keep their own cards underneath, restored when the context ends.
// A drawn sign on a card's title line (ParameterBar), in the title's colour: Language, Settings' F3.
enum class SoftSign : uint8_t { None, Language };
struct SoftKey {
    TextRef title, value; // Localized texts keep their shorter versions for the card (ParameterBar).
    bool live = false; // The key acts here. An inert card is drawn muted and never accented.
    SoftSign sign = SoftSign::None;
};
struct SoftKeys {
    static constexpr unsigned Count = 4, None = Count;
    SoftKey keys[Count];
    unsigned selected = None; // The live card of the panel open now, accented (None: no accent).

    // Rows (PropertyNavigator): F4 goes back from the list, or cancels the field being edited.
    static SoftKeys list(bool editing) {
        SoftKeys k;
        k.keys[3] = editing ? SoftKey{TextId::Cancel, TextId::Field, true} : SoftKey{TextId::Back, "", true};
        return k;
    }
    // A step F4 abandons (a confirmation, a calibration in progress).
    static SoftKeys cancel(TextRef what) {
        SoftKeys k;
        k.keys[3] = {TextId::Cancel, what, true};
        return k;
    }
    // The Remote lock: no local key acts (MENU hold leaves it).
    static SoftKeys locked() {
        SoftKeys k;
        k.keys[0] = {TextId::Remote, TextId::Locked, false}; // Short: a user's Mono card font keeps it whole.
        return k;
    }
    // The live keys in one line, where the cards cannot be shown (the image preview's 256x192 picture
    // leaves no room for them): "F2 Full  F3 Delete  F4 Back", each title in its shortest version.
    void line(char *output, size_t capacity) const {
        if (!capacity) return;
        size_t used = 0;
        output[0] = 0;
        for (unsigned i = 0; i < Count; ++i) {
            if (!keys[i].live) continue;
            char key[6];
            std::snprintf(key, sizeof key, "%sF%u ", used ? "  " : "", i + 1);
            const auto &title = keys[i].title;
            const char *text = title.localized() ? tr(title.id, i18n::Variant::Compact) : title.raw;
            if (!utf8::append(output, capacity, used, key, std::strlen(key)) ||
                !utf8::append(output, capacity, used, text, std::strlen(text))) return;
        }
    }
};
} // namespace openosc::ui
