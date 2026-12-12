#pragma once
#include "esp_http_server.h"
#include <cstdio>

// The CMake file turns this on for the application. Recovery serves the same layout in English only.
#ifndef OPENOSC_WEB_I18N
#define OPENOSC_WEB_I18N 0
#endif
#if OPENOSC_WEB_I18N
#include "i18n.hpp"
#endif

namespace openosc::companion::web {
inline constexpr char Head[] = R"html(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="theme-color" content="#0f151b">
<title>OpenOSC · Wireless Module</title>
<style>
:root{color-scheme:dark;--bg:#0f151b;--panel:#161e26;--line:#273440;--field:#0f151b;--edge:#3b4c5b;--ink:#e6edf3;
--muted:#9fb0bf;--accent:#4fd1c5;--accent-ink:#04211e;--danger:#ff8f86}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
.frame{max-width:54rem;margin:auto;padding:0 .75rem 2rem}
h1,h2,h3,p{margin:0}
.top{display:flex;align-items:center;gap:.75rem;min-height:3.25rem;border-bottom:1px solid var(--line)}
.brand{display:flex;align-items:center;flex-wrap:wrap;gap:0 .45rem;margin-right:auto;min-width:0}
.brand a{display:inline-flex;align-items:center;min-height:40px;color:var(--ink);font-weight:750;font-size:1.05rem;text-decoration:none}
.brand h1{font-size:1.05rem;font-weight:500;color:var(--muted)}
.brand h1::before{content:"/";margin-right:.45rem;color:var(--edge)}
.github{display:inline-flex;align-items:center;min-height:40px;padding:0 .7rem;border:1px solid var(--line);
border-radius:6px;color:var(--muted);font-size:.875rem;text-decoration:none;white-space:nowrap}
@media(max-width:23rem){.top{gap:.5rem}.brand{gap:0 .3rem}.brand h1::before{margin-right:.3rem}.brand a,.brand h1{font-size:.95rem}.github{padding:0 .5rem}}
.github:hover{color:var(--ink);border-color:var(--edge)}
.top select{flex:none;width:auto;min-height:40px;padding:.2rem .5rem;font-size:.875rem}
.settings-menu{position:relative;margin-top:.9rem;z-index:1}
.settings-nav{display:grid;gap:.2rem;padding:.35rem;border:1px solid var(--line);border-radius:8px;background:var(--bg)}
.settings-nav a{display:flex;align-items:center;min-height:44px;padding:.45rem .75rem;border-radius:5px;
color:var(--muted);text-decoration:none;font-weight:600;font-size:.9rem;line-height:1.2}
.settings-nav a:hover{color:var(--ink);background:var(--panel)}
.settings-nav a[aria-current]{color:var(--accent);background:var(--panel);box-shadow:inset 2px 0 var(--accent)}
@media(width < 48rem){
  .settings-menu:has(.menu-toggle:not([hidden])){position:sticky;top:0;margin-top:.55rem;padding:.35rem 0;background:var(--bg)}
  .menu-toggle:not([hidden]) + .settings-nav{display:none;position:absolute;top:100%;left:0;
  width:min(14rem,100%);box-shadow:0 .6rem 1.5rem #0008}
  .menu-toggle[aria-expanded="true"] + .settings-nav{display:grid}
}
@media(min-width:48rem){
  .frame:has(.settings-layout){max-width:68rem}
  .settings-layout{display:grid;grid-template-columns:12rem minmax(0,1fr);gap:1.25rem;align-items:start}
  .settings-menu{position:sticky;top:.9rem}
  .settings-menu .menu-toggle{display:none}
}
main{min-width:0;container-type:inline-size}
main section{padding-top:.9rem}
h2{font-size:.8rem;font-weight:650;letter-spacing:.06em;text-transform:uppercase;color:var(--muted);margin:0 0 .45rem .1rem}
h3{font-size:.95rem;font-weight:650}
.hint{color:var(--muted);font-size:.85rem}
.panel{background:var(--panel);border:1px solid var(--line);border-radius:8px;min-width:0}
.row{display:grid;gap:.6rem 1rem;padding:.8rem .9rem;border-top:1px solid var(--line);min-width:0}
.row:first-child{border-top:0}
.fields{display:grid;gap:.6rem;grid-template-columns:repeat(auto-fit,minmax(min(100%,10.5rem),1fr));min-width:0}
@media(min-width:42rem){.frame{padding:0 1.25rem 2.5rem}}
@container(min-width:39.5rem){
  .row{grid-template-columns:12rem minmax(0,1fr) 11rem;align-items:end}
  .row>:first-child{align-self:center}.row>button{grid-column:3}
  .row>.fields:first-child{grid-column:1 / 3;align-self:end}
}
label{display:grid;align-content:end;gap:.25rem;color:var(--muted);font-size:.85rem;font-weight:550;min-width:0}
input,select,textarea,button,.button{font:inherit;min-height:42px;border-radius:6px}
input,select,textarea{width:100%;min-width:0;font-size:1rem;border:1px solid var(--edge);background:var(--field);color:var(--ink);padding:.45rem .6rem}
textarea{resize:vertical}
input[type=file]{font-size:.9rem;padding:.35rem .4rem}
input::file-selector-button{margin-right:.5rem;color:var(--ink);background:#24313d;border:0;border-radius:4px;padding:.3rem .55rem;font:inherit}
button,.button{display:inline-flex;align-items:center;justify-content:center;gap:.4rem;border:1px solid transparent;padding:.4rem .9rem;
color:var(--accent-ink);background:var(--accent);font-weight:650;cursor:pointer;text-decoration:none}
button:hover,.button:hover{background:#7ee3d9}
button:disabled{opacity:.5;cursor:wait}
.quiet{color:var(--ink);background:transparent;border-color:var(--edge)}
.quiet:hover{color:var(--ink);background:#202b35}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.upload{padding:0 .9rem .8rem}
.update-target{margin:0 .1rem .65rem}
progress{width:100%;height:.5rem;accent-color:var(--accent)}
#upload-status:not(:empty){margin-top:.4rem;color:var(--muted);font-size:.9rem;white-space:pre-wrap;overflow-wrap:anywhere}
.mode{display:grid;gap:.6rem;padding:.8rem .9rem;margin-top:.9rem;border-left:3px solid var(--accent)}
@container(min-width:39.5rem){.mode{grid-template-columns:minmax(0,1fr) auto;align-items:center}}
.note{display:grid;gap:.7rem;justify-items:start;padding:.9rem;margin-top:.9rem}
.signal-levels{margin:0}
.signal-levels dt{color:var(--muted);font-size:.85rem;font-weight:550}
.signal-levels dd{margin:0;min-height:42px;display:flex;align-items:center;font-variant-numeric:tabular-nums}
[data-quality=good]{color:#7ee3a0}[data-quality=fair]{color:#f2c66d}[data-quality=weak]{color:var(--danger)}
</style>
</head>
<body>
<div class="frame">
<header class="top">
<div class="brand"><a href="/">OpenOSC</a><h1>Wireless Module</h1></div>
)html";
inline constexpr char HeadEnd[] = R"html(<a class="github" href="https://github.com/bve/OpenOSC" target="_blank" rel="noopener noreferrer">GitHub ↗</a>
</header>
)html";
inline constexpr char NavigationScript[] = R"html(
<script>
(() => {
  const menu = document.querySelector('.settings-menu');
  const toggle = menu.querySelector('.menu-toggle');
  const links = [...menu.querySelectorAll('a[href^="#"]')];
  const sections = links.map(link => document.getElementById(link.hash.slice(1)));
  if (!links.length || sections.some(section => !section)) return;
  const menuOpen = () => toggle.getAttribute('aria-expanded') === 'true';
  const setMenu = open => toggle.setAttribute('aria-expanded', String(open));
  function closeMenu() {
    if (menuOpen() && toggle.getClientRects().length) toggle.focus({preventScroll:true});
    setMenu(false);
  }
  function selectSection() {
    const active = Math.max(0, links.findIndex(link => link.hash === location.hash));
    links.forEach((link, index) => {
      sections[index].hidden = index !== active;
      if (index === active) link.setAttribute('aria-current', 'page');
      else link.removeAttribute('aria-current');
    });
    window.dispatchEvent(new CustomEvent('openosc:section', {detail:sections[active].id}));
  }
  links.forEach(link => link.addEventListener('click', event => {
    if (event.button !== 0 || event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    event.preventDefault();
    if (location.hash !== link.hash) history.pushState(null, '', link.hash);
    selectSection();
    closeMenu();
    window.scrollTo(0, 0);
  }));
  toggle.addEventListener('click', () => setMenu(!menuOpen()));
  menu.addEventListener('keydown', event => {
    if (event.key === 'Escape' && menuOpen()) closeMenu();
  });
  document.addEventListener('click', event => {
    if (menuOpen() && !menu.contains(event.target)) setMenu(false);
  });
  window.addEventListener('hashchange', selectSection);
  toggle.hidden = false;
  selectSection();
})();
</script>
)html";

inline esp_err_t begin(httpd_req_t *req) {
#if OPENOSC_WEB_I18N
    // Before the first chunk: sending it purges the request headers (the cookie and Accept-Language).
    const auto &language = i18n::requestLanguage(req);
#endif
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (httpd_resp_sendstr_chunk(req, Head) != ESP_OK) return ESP_FAIL;
#if OPENOSC_WEB_I18N
    if (i18n::selector(req, language) != ESP_OK) return ESP_FAIL;
#endif
    if (httpd_resp_sendstr_chunk(req, HeadEnd) != ESP_OK) return ESP_FAIL;
#if OPENOSC_WEB_I18N
    return i18n::script(req, language);
#else
    return ESP_OK;
#endif
}
inline esp_err_t end(httpd_req_t *req) {
    if (httpd_resp_sendstr_chunk(req, "</div></body></html>") != ESP_OK) return ESP_FAIL;
    return httpd_resp_sendstr_chunk(req, nullptr);
}
// A refused request, as a page in the chosen language instead of a bare text body.
inline esp_err_t fail(httpd_req_t *req, const char *status, const char *message) {
    char content[496];
    const int size = std::snprintf(content, sizeof content,
        "<main><div class=\"panel note\" role=\"alert\"><h3>Error</h3><p class=\"hint\">%s</p>"
        "<a class=\"button\" href=\"/\">Back to settings</a></div></main>",
        message);
    if (size < 0 || size >= int(sizeof content)) return ESP_FAIL;
    httpd_resp_set_status(req, status);
    if (begin(req) != ESP_OK || httpd_resp_sendstr_chunk(req, content) != ESP_OK) return ESP_FAIL;
    return end(req);
}
inline esp_err_t accepted(httpd_req_t *req, const char *message, const char *section) {
    char content[496];
    const int size = std::snprintf(content, sizeof content,
        "<main><div class=\"panel note\" role=\"status\"><h3>Settings request accepted</h3><p class=\"hint\">%s</p>"
        "<a class=\"button\" href=\"/#%s\">Back to settings</a></div></main>",
        message, section);
    if (size < 0 || size >= int(sizeof content)) return ESP_FAIL;
    httpd_resp_set_status(req, "202 Accepted");
    if (begin(req) != ESP_OK || httpd_resp_sendstr_chunk(req, content) != ESP_OK) return ESP_FAIL;
    return end(req);
}
}
