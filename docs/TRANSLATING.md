# Translating OpenOSC

The instrument's interface is available in English (the default and the fallback), German, Simplified Chinese,
Russian, Spanish, Ukrainian, French, Slovak, Italian, Korean, Dutch, Polish and Persian. Choose the language in **Settings → Language**. The list shows each
language in its own name, the change applies at once without a restart, and the choice is saved with
the other settings.

This guide covers the locale files, the shorter versions of a text, the fonts, and the checks that run
before a build.

## Files

| Path | Purpose |
| --- | --- |
| `locales/languages.json` | The languages in menu order. English is first. `complete: true` makes a missing text an error. |
| `locales/en.json` | Every text identifier and its English text: the reference for placeholders. |
| `locales/<code>.json` | One language (`de`, `zh-CN`, `ru`, `es`, `uk`, `fr`, `sk`, `it`, `ko`, `nl`, `pl`, `fa`). The file name is the language code. |
| `scripts/i18n.py` | Validates the locales and generates the firmware tables. |
| `include/openosc/i18n/text_id.hpp`, `src/i18n/catalog.cpp` | Generated tables (checked in, never edited by hand). |
| `config/fonts.json`, `scripts/build_fonts.py` | Font sources, the characters each font carries, and the coverage check. |

A locale file:

```json
{
    "schema": 1,
    "language": {"code": "ru", "name": "Русский", "english": "Russian"},
    "strings": {
        "measure_over": {"full": "Измерять по", "short": "Изм. по"},
        "uptime": {"full": "Работа {time}", "compact": "{time}"},
        "page_display": "ЭКРАН"
    }
}
```

- `language.name` is the language's own name, as the Language list shows it.
- A string is a text, or an object with `full` and optionally `short`, `compact` and `note`. A `note`
  explains the context for translators and is not included in the firmware.
- When the FULL label names a feature omitted from LITE, use `lite` for the corresponding LITE label.
  It replaces all length variants in LITE. Keep the same placeholders as in `full`.
- Identifiers are `lower_snake_case`. Texts are UTF-8 in Unicode NFC form, with no byte order mark,
  no leading or trailing spaces, and no control characters except `\n` for a second line in a notice.
- Ukrainian text uses `ʼ` (U+02BC) as its apostrophe.
- Persian text joins its letters with zero-width non-joiners (ZWNJ, U+200C) where orthography
  requires them, and keeps Latin digits: the firmware formats readings and times as ASCII digits,
  and mixing Persian digits with them on one screen looks broken.
- Arabic-script text is written in its base letters. `scripts/i18n.py` stores it shaped
  (`scripts/arabic_script.py`): each letter becomes its contextual presentation form, the joiners
  are dropped, and each placeholder is set between left-to-right marks, so a value keeps its digit
  groups in order. LVGL orders the right-to-left runs when it draws (`LV_USE_BIDI`). Combining marks
  (harakat) are refused, as LVGL cannot place them on their letter.
- Placeholders are named: `{value}`, `{time}`. A translation uses the same names as English, in any
  order. Write `{{` and `}}` for literal braces. A text has at most four placeholders.
- In `en.json`, a text with two or more placeholders lists them under `args` in the order the firmware
  passes them, for example `{"full": "Channel {channel}: {level}", "args": ["channel", "level"]}`.
  Rewording the English text keeps that order; change `args` only together with the code that calls
  it.

## Shorter versions

Components measure the text in its font and box and choose what to show in this order:

1. `full` in the component's nominal font;
2. `short`, then `compact`, in the nominal font;
3. the same versions in a smaller or condensed font the component allows;
4. more than one line, where the component's box allows it;
5. an ellipsis, only as the last resort and only for names and titles.

Readings, numbers, units, warnings and setting values are never cut. When none of their versions fits,
the host diagnostics report them as an overflow. Provide `short` (and `compact` if needed) wherever the
full text is long: there is no fixed character limit, because the width depends on the letters and the
font. A missing `short` uses `full`, and a missing `compact` uses `short`. Each version must be no wider
than the one before it (a test checks this).

The pseudo-locale `en-XA` (host builds with `OPENOSC_I18N_PSEUDO`) makes every English text about
40 % longer with multi-byte letters. It is used to find components that cannot adapt yet.

## What stays in English

Some texts are the same in every language, because they match the instrument's keys, external
interfaces or fixed-width listings:

- physical key names (MENU, MODE, HOLD, AUTO, REL, F1–F4), channel names (CH1, CH2), units and SI
  prefixes, protocol names and field names. Write unit symbols as `en.json` does (V, mV, mA, Hz, kHz,
  MHz, ns, us, ms, s, dB, dBm, dBFS, KiB): the firmware prints every value with them, so a translated
  label next to a value uses the same symbol. The Scope's coupling options read DC and AC in every
  language, so a prompt names them that way;
- the capture state in the status bar (RUN, STOP, WAIT, TRIG'D, AUTO, SGL WAIT, ROLL, SINGLE, RAW) and
  the DMM annunciators (HOLD, A-HOLD, WAIT, DELAY, OL, REC, REL);
- measurement tags on the Scope (Vpp, f, RMS, ...) and the decoder's table, strip and detail lines;
- SCPI commands and replies, USB descriptors, settings and file keys, CSV and JSON formats;
- the Recovery bootloader, which is a separate image with its own 5×7 font.

## Adding a language

1. Copy `locales/en.json` to `locales/<code>.json`, set `language`, and translate the strings.
   Remove all `args` fields from the copy: placeholder argument order belongs only to `en.json`.
2. Add `{"code": "<code>", "complete": false}` to `locales/languages.json`. Untranslated texts show
   in English. Set `complete` to `true` once every text is translated.
3. Run `python3 scripts/i18n.py generate`. `python3 scripts/i18n.py report` lists missing texts and
   texts identical to English.
4. Run `python3 scripts/build_fonts.py` to add the language's characters to the fonts. It needs
   network access once (the sources are pinned by URL and SHA-256 and cached in `build/fonts/`),
   Python `fontTools`, and Node.js for `lv_font_conv`. Scripts beyond Latin, Cyrillic and CJK need a
   source font with those glyphs in `config/fonts.json`.
5. Build both models with the language and check the flash use (`OPENOSC_RELEASE_LANGUAGE=<code> pio run`).
   The glyph bitmaps a language adds beyond English go to the font pack of the `.OSC` (see
   [Fonts](#fonts)), so they count against the storage drive.

## Images and languages

Every registered language is validated by `scripts/i18n.py`, generated into the checked-in tables,
covered by the host tests (`native`, `native_ui`) and released as its own English + language `.OSC`.
The STM32 application image chooses which languages it stores:

| Build | Languages in the image |
| --- | --- |
| `pio run` | English. The texts of all languages together do not fit in flash. |
| `OPENOSC_RELEASE_LANGUAGE=<code> pio run` | English and that language, as in the release. `fa` gives English + Persian. |
| `OPENOSC_LANGUAGES=pl,fa pio run` | English and the listed languages, in menu order. Use this for development images with a few languages. The build stops if the image does not fit in flash. |

Set only one of the two variables. The release build creates an English-only `.OSC` and a separate
English + one language `.OSC` for each registered translation on both models. Each bilingual file
bundles the fonts it needs.

## Checks

| Command | What it checks |
| --- | --- |
| `python3 scripts/i18n.py check` | Locale files valid (schema, UTF-8, duplicates, identifiers, placeholders, complete languages) and generated tables current. The firmware build runs this too. |
| `python3 scripts/build_fonts.py --check` | Every character of every locale is in each localized font or its fallback chain. |
| `python3 -m unittest discover -s scripts/tests` | The generator's validation, fallbacks, placeholder order, reproducible output and pseudo-locale. |
| `pio test -e native` | Language selection, fallback to English, UTF-8 handling, template expansion into small buffers. |
| `pio test -e native_ui` | Glyphs through LVGL for every text, UTF-8 measurement, version and font choice, every Settings page in every language through the real views (no cut setting or value), the saved language setting. |
| `python3 scripts/test_ui_screens.py` | The main screens of every language through the real views (Scope with a record, its FFT and Trigger panel, the DMM digital and analog, the generator and its Wave panel, the Bode plot, results and table, the decoder's panel, table and strip with decoded events, a long notice) under AddressSanitizer and UndefinedBehaviorSanitizer: no cut setting, value, reading or state, no label outside its box or the screen, no text shortened by its buffer. The public CI runs this too. |

`OPENOSC_SCREENSHOTS=<directory> pio test -e native_ui -f test_ui_settings_pages` also writes each
Settings page in each language as a BMP for review.

`python3 scripts/test_ui_screens.py` writes every finding to `build/tests/ui_screens/report.tsv`.
With `--screenshots` it also writes each screen in each language as
`build/tests/ui_screens/<code>-<screen>.bmp`.

## Layout

The layout contract that components follow (`ui::TextFit` in `include/openosc/ui/components/text_fit.hpp`):

- Text is measured with LVGL's own layout (`lv_text_get_size`), so fallback fonts, multi-byte UTF-8
  and line breaks count exactly as they are drawn.
- A component fits its text when the text, the font, the box or the language changes, never per frame.
- Menu rows give a long name more of the row and keep the value whole. Soft key cards keep four
  equal zones. A Settings breadcrumb keeps the current page and replaces outer pages with an ellipsis.
  Notices take two lines, in the condensed font if needed; a longer one grows upward to the status bar.
  A panel's notice takes up to three lines, and its rows move down.
- Plots, the Bode view and the decoder table keep their geometry. Their labels use shorter versions.

Host builds with `OPENOSC_TEXT_DIAGNOSTICS` record every text that needed an ellipsis or did not fit,
with the language, screen, component, text identifier, version, font size, box, measured size and
outcome. Buffers that had to shorten a formatted text are counted too.

## Fonts

| Font | Use | Characters |
| --- | --- | --- |
| `ui_11c`, `ui_12`, `ui_14`, `ui_24` (IBM Plex Sans) | Interface text | ASCII, symbols, Latin and Cyrillic letters of the locales |
| `mono_12`, `mono_14`, `mono_24` (Noto Sans Mono) | Values and tables | The same set |
| `cjk_12`, `cjk_14`, `cjk_24` (Noto Sans SC) | Fallback of the faces above | The ideographs and CJK punctuation of the locales |
| `hangul_12`, `hangul_14`, `hangul_24` (Noto Sans KR) | Fallback of `cjk_*` | The Hangul syllables of the locales |
| `arabic_12`, `arabic_14`, `arabic_24` (Vazirmatn) | Fallback of `hangul_*` | The presentation forms and punctuation of the shaped Persian texts |
| `arrows_12` | Menu down arrow before `cjk_12` | U+2193 |

Each face keeps the line height and baseline of its ASCII set, so English layouts do not move. All
fonts are 4 bits per pixel. The text and digit faces from 24 px up are RLE-compressed (`LV_USE_FONT_COMPRESSED`,
`compress` in `config/fonts.json`). The 11 to 14 px faces stay uncompressed because every menu and the Scope draw
them. `scripts/compress_dmm_fonts.py --source-ref <uncompressed-revision> --write` repacks the checked-in pixels of
the large DMM reading faces, some of which the generator does not make, without changing them. The font licenses (SIL Open Font License 1.1)
are next to the fonts in `src/ui/fonts/`.

The firmware build splits the localized faces (`ui_*`, `mono_*`, `cjk_*`, `hangul_*` and `arabic_*`) with
`scripts/font_pack.py`. The firmware keeps every glyph's metrics, the character maps and line metrics,
and the bitmaps of ASCII, the default symbols, every character of the English texts and of each
language's own name, so English and **Settings → Language** never depend on the pack. The other
bitmaps, unchanged, form the font pack of the `.OSC` file. Recovery publishes it as
`/openosc/FONTS/LNG-XXXXXXXX.FNT`, named by its CRC-32, and the firmware uses the pack it was built with.
A refresh reads those glyphs through a small cache. German, Chinese, Russian, Spanish, Ukrainian, French, Italian, Korean, Dutch, Polish and Persian
need the pack. While it is unavailable, the firmware uses English. The host tests (`pio test -e native_ui`)
exercise the checked-in fonts and the glyph cache.
