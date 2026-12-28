#pragma once
#include "esp_http_server.h"
#include "nvs.h"
#include "i18n_de.hpp"
#include "i18n_es.hpp"
#include "i18n_fr.hpp"
#include "i18n_it.hpp"
#include "i18n_ru.hpp"
#include "i18n_uk.hpp"
#include "i18n_zh_CN.hpp"
#include <cctype>
#include <cstdio>
#include <string_view>

// Language of the web pages. The module sends English pages plus, for another language, a dictionary that maps each
// English text to its translation. A script in the browser replaces the texts, so a missing entry stays English.
namespace openosc::companion::web::i18n {
struct Language {
    const char *tag;         // Language tag, also the value of the "lang" cookie
    const char *name;        // Shown in the selector, in the language itself
    const char *dictionary;  // JSON object: English text -> translation
};

// English first: it is the default and needs no dictionary.
inline constexpr Language Languages[] = {
    {"en", "English", "{}"},
    {"de", "Deutsch", DictionaryDe},
    {"es", "Español", DictionaryEs},
    {"fr", "Français", DictionaryFr},
    {"it", "Italiano", DictionaryIt},
    {"ru", "Русский", DictionaryRu},
    {"uk", "Українська", DictionaryUk},
    {"zh-CN", "简体中文", DictionaryZhCn},
};

inline const Language *find(std::string_view tag) {
    for (const auto &language : Languages) {
        if (tag == language.tag) return &language;
    }
    return nullptr;
}

// The first language whose tag starts with this primary subtag: "zh" finds zh-CN, as do zh-TW and zh-Hant.
inline const Language *findPrimary(std::string_view primary) {
    for (const auto &language : Languages) {
        const std::string_view tag(language.tag);
        if (tag.substr(0, tag.find('-')) == primary) return &language;
    }
    return nullptr;
}

// The choice is kept on the module, so it survives a restart and does not depend on the browser keeping cookies
// (captive-portal windows often drop them).
inline constexpr char StorageNamespace[] = "openosc_web";
inline constexpr char StorageKey[] = "lang";

inline const Language *fromStorage() {
    nvs_handle_t nvs;
    if (nvs_open(StorageNamespace, NVS_READONLY, &nvs) != ESP_OK) return nullptr;
    char tag[8];
    size_t size = sizeof tag;
    const esp_err_t result = nvs_get_str(nvs, StorageKey, tag, &size);
    nvs_close(nvs);
    return result == ESP_OK ? find(tag) : nullptr;
}

inline bool store(const Language &language) {
    nvs_handle_t nvs;
    if (nvs_open(StorageNamespace, NVS_READWRITE, &nvs) != ESP_OK) return false;
    const bool saved = nvs_set_str(nvs, StorageKey, language.tag) == ESP_OK && nvs_commit(nvs) == ESP_OK;
    nvs_close(nvs);
    return saved;
}

// The selector also stores the choice as "lang=<tag>" in a cookie.
inline const Language *fromCookie(httpd_req_t *req) {
    char header[192];
    if (httpd_req_get_hdr_value_str(req, "Cookie", header, sizeof header) != ESP_OK) return nullptr;
    std::string_view text(header);
    while (!text.empty()) {
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        const auto end = text.find(';');
        const auto pair = text.substr(0, end);
        if (pair.substr(0, 5) == "lang=") return find(pair.substr(5));
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return nullptr;
}

// The first supported entry of "de-DE,de;q=0.9,en;q=0.8" wins. Only the primary subtag counts, and the weights are not
// evaluated.
inline const Language *fromAcceptLanguage(httpd_req_t *req) {
    char header[128];
    if (httpd_req_get_hdr_value_str(req, "Accept-Language", header, sizeof header) != ESP_OK) return nullptr;
    std::string_view text(header);
    while (!text.empty()) {
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        const auto end = text.find(',');
        auto tag = text.substr(0, end);
        tag = tag.substr(0, tag.find_first_of("-;"));
        char lower[8] = {};
        if (tag.size() < sizeof lower) {
            for (size_t index = 0; index < tag.size(); ++index) lower[index] = char(std::tolower(static_cast<unsigned char>(tag[index])));
            if (const auto *language = findPrimary(lower)) return language;
        }
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return nullptr;
}

// The language picked with the selector, or nullptr while the pages follow the browser.
inline const Language *chosenLanguage(httpd_req_t *req) {
    if (const auto *language = fromStorage()) return language;
    return fromCookie(req);
}

inline const Language &requestLanguage(httpd_req_t *req) {
    if (const auto *language = chosenLanguage(req)) return *language;
    if (const auto *language = fromAcceptLanguage(req)) return *language;
    return Languages[0];
}

// The chosen language for the OpenOSC Panel that the module serves: {"language":"de"}. An empty tag leaves the Panel
// in the language of the browser, as these pages are.
inline esp_err_t sendChosenLanguage(httpd_req_t *req) {
    const auto *language = chosenLanguage(req);
    char body[32];
    const int size = std::snprintf(body, sizeof body, "{\"language\":\"%s\"}", language ? language->tag : "");
    if (size < 0 || size >= int(sizeof body)) return ESP_FAIL;
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body, size);
}

inline esp_err_t selector(httpd_req_t *req, const Language &current) {
    if (httpd_resp_sendstr_chunk(req, "<select class=\"lang\" id=\"lang\" aria-label=\"Language\">") != ESP_OK) return ESP_FAIL;
    for (const auto &language : Languages) {
        char option[96];
        const int size = std::snprintf(option, sizeof option, "<option value=\"%s\" lang=\"%s\"%s>%s</option>",
                                       language.tag, language.tag, &language == &current ? " selected" : "", language.name);
        if (size < 0 || size >= int(sizeof option) || httpd_resp_sendstr_chunk(req, option) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(req, "</select>\n");
}

// Defines t(text, {name: value}) for the page scripts and translates the page once it is complete and again whenever
// a script adds or changes text. Texts of the instrument's files and folders carry translate="no" and stay as they are.
inline constexpr char Runtime[] = R"html(
<script>
(() => {
  const dict = window.I18N || {}, has = Object.prototype.hasOwnProperty;
  window.t = (key, values = {}) => {
    let text = has.call(dict, key) ? dict[key] : key;
    for (const name of Object.keys(values)) text = text.split('{' + name + '}').join(values[name]);
    return text;
  };
  document.documentElement.lang = window.I18N_LANG || 'en';
  const selector = document.getElementById('lang');
  let current = selector?.value, failure = null;
  if (selector) selector.addEventListener('change', async () => {
    const tag = selector.value;
    // The module keeps the choice, so the page stays in this language after a restart and in every browser.
    let saved = false;
    try {
      const response = await fetch('/language', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'},
                                                 body: 'lang=' + encodeURIComponent(tag)});
      saved = response.ok;
    } catch (error) {}
    if (!saved) {
      // Not stored: the page keeps its language and says so.
      selector.value = current;
      if (!failure) {
        failure = document.createElement('div');
        failure.className = 'panel note';
        failure.setAttribute('role', 'alert');
        const title = document.createElement('h3'), text = document.createElement('p');
        title.textContent = t('Error');
        text.className = 'hint';
        text.textContent = t('Could not save the language');
        failure.append(title, text);
        selector.closest('header').after(failure);
      }
      return;
    }
    current = tag;
    document.cookie = 'lang=' + encodeURIComponent(tag) + ';path=/;max-age=31536000;SameSite=Lax';
    // The result page of a form must not be submitted again.
    if (location.pathname === '/') location.reload(); else location.assign('/');
  });
  if (!Object.keys(dict).length) return;
  const skipped = new Set(['SCRIPT', 'STYLE', 'TEXTAREA']);
  const written = new WeakMap();
  // The pages name their chip (ESP32-C3, ESP32-S3 or ESP32-C6); the dictionaries write it as {chip}.
  const chipName = /ESP32-(?:C3|S3|C6)/;
  const lookup = text => {
    const original = text.trim();
    if (!original) return null;
    if (has.call(dict, original)) return [original, dict[original]];
    const chip = chipName.exec(original);
    const key = chip && original.replace(chip[0], '{chip}');
    return key && has.call(dict, key) ? [original, dict[key].split('{chip}').join(chip[0])] : null;
  };
  function walk(node) {
    if (node.nodeType === Node.TEXT_NODE) {
      if (written.get(node) === node.data) return;
      const hit = lookup(node.data);
      if (hit) {
        node.data = node.data.replace(hit[0], () => hit[1]);
        written.set(node, node.data);
      }
    } else if (node.nodeType === Node.ELEMENT_NODE && !skipped.has(node.tagName) && node.getAttribute('translate') !== 'no') {
      for (const name of ['placeholder', 'aria-label', 'title']) {
        const hit = lookup(node.getAttribute(name) || '');
        if (hit) node.setAttribute(name, hit[1]);
      }
      node.childNodes.forEach(walk);
    }
  }
  function translate(node) {
    const element = node.nodeType === Node.ELEMENT_NODE ? node : node.parentElement;
    if (!element?.closest('[translate="no"]')) walk(node);
  }
  function start() {
    const title = lookup(document.title);
    if (title) document.title = title[1];
    translate(document.body);
    new MutationObserver(records => {
      for (const record of records) {
        if (record.type === 'characterData') translate(record.target);
        else record.addedNodes.forEach(translate);
      }
    }).observe(document.body, {childList: true, subtree: true, characterData: true});
  }
  // The first pass waits for the whole page: a text can arrive in several pieces while it is being parsed.
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start);
  else start();
})();
</script>
)html";

inline esp_err_t script(httpd_req_t *req, const Language &language) {
    char prefix[64];
    const int size = std::snprintf(prefix, sizeof prefix, "<script>window.I18N_LANG=\"%s\";window.I18N=", language.tag);
    if (size < 0 || size >= int(sizeof prefix) || httpd_resp_sendstr_chunk(req, prefix) != ESP_OK ||
        httpd_resp_sendstr_chunk(req, language.dictionary) != ESP_OK ||
        httpd_resp_sendstr_chunk(req, ";</script>") != ESP_OK) return ESP_FAIL;
    return httpd_resp_sendstr_chunk(req, Runtime);
}
}
