/*
 * mxbui_plugin_api.h - settings interface of MXB-UI for other plugins
 *
 * Other MX Bikes plugins (.dlo) can put their settings into the game's Settings, page "Plugins" (a dropdown chooses
 * the plugin, its pages are listed on the left, its settings on the right - drawn with the game's own controls in the
 * active theme). The plugin stays the owner of its settings: it describes them (JSON), MXB-UI shows them and sends
 * back what the player did; the plugin applies it, saves it where and how it wants, and describes the new state.
 *
 * Header only, plain C (C++ welcome). No link dependency: if MXB-UI is not installed, MXBUI_Load() returns NULL and
 * your plugin simply keeps its own menu. Recommended: keep your own menu AND offer the settings here (players without
 * MXB-UI notice nothing); you may also hide your menu when MXB-UI is there, or ship none and require MXB-UI. Full reference: MXBIKES-HTMLUI-DEVELOPER.md, "Settings of other plugins".
 *
 *   static const MXBUI_Api* ui; static int uiHandle;
 *   static void OnUiEvent(int h, const char* ev, void* user) {      // called by MXB-UI on the game thread, also in the menus
 *       HandleEvent(ev);                                            // {"type":"set","id":"scale","value":1.2} ...
 *       ui->Publish(h, BuildJson());                                // describe the new state
 *   }
 *   // in Startup():
 *   if ((ui = MXBUI_Load()) != NULL && (uiHandle = ui->Register("myplugin", "My Plugin", "1.2.0", "Me")) > 0) {
 *       ui->SetCallback(uiHandle, OnUiEvent, NULL);
 *       ui->Publish(uiHandle, BuildJson());
 *   }
 *   // whenever your settings change by other means (hotkeys, your own menu): ui->Publish(uiHandle, BuildJson());
 *   // in Shutdown(): if (ui) ui->Unregister(uiHandle);
 * Version badge (Ctrl+V in the game): MXB-UI shows "<game version> - <plugins> - MXB-UI x.y.z". Your plugin appears
 * there with the name and version you pass to Register() - nothing else to do. A plugin without settings can name
 * itself in one line instead (no Register needed):   MXBUI_PLUGIN_INFO("My Plugin", "1.2.0", "Me");
 * Without either, MXB-UI reads the Windows version resource of your .dlo (ProductName + ProductVersion), if it has one.
 *
 * The game calls plugins only while riding - in the menus MXB-UI's callback is the way to get the player's actions.
 * Without a callback, Poll() returns the events instead (e.g. from your own thread or RunTick).
 * Decide your Startup() result before registering: a plugin that returns -1 is unloaded by the game, so register only
 * when you return 0 or more. A module that set a callback stays loaded until the game exits. There is no "close" event
 * when the game exits - save in Shutdown() too.
 *
 * ---- Description (Publish), UTF-8 JSON -----------------------------------------------------------------------------
 * {
 *   "lang": { "de": { "English text": "Deutsch" } },   // optional: translations of your own texts for the interface language MXB-UI
 *                                                // told you (event {"type":"lang","code":"de"}) - the English text is the key,
 *                                                // "{0}" a placeholder; send it once. Or ship lang\<code>.json in your data
 *                                                // folder and send nothing (documentation: "Translations")
 *   "pages": [                                   // the plugin's pages (left list), in order
 *     { "id": "general", "label": "General", "group": "Basics",   // group: optional heading in the list
 *       "items": [ ... ] },                      // items: optional - see "page" below
 *                                                // "menu": 1 (optional) - a page about the menus only: not offered in the window on the track
 *     ...
 *   ],
 *   "page": "general",                           // optional: the page the "items" below belong to (lazy plugins)
 *   "items": [ ... ],                            // optional: items of "page" (send only the page that is shown)
 *   "profiles": { "label": "Profile", "list": ["Practice", "Race"], "active": 0 },   // optional preset/profile chooser
 *   "actions": [ { "id": "reset_page", "label": "Reset page" }, { "id": "save", "label": "Save" } ],  // footer buttons
 *   "status": "Saved to mxbmrp3_settings.ini"    // optional one-line status (bottom)
 * }
 * Items (all: "id" unique within the plugin, "label", optional "tooltip", "enabled": false = greyed out,
 *        "modified": true = differs from the default - marked in the list):
 *   { "type": "heading", "label": "Display" }
 *   { "type": "note", "text": "Long text, wrapped" }
 *   { "type": "toggle", "id": "title", "label": "Show title", "value": true }
 *   { "type": "choice", "id": "mode", "label": "Mode", "value": 1, "options": ["Off", "Compact", "Full"] }
 *          2 options or "style":"arrows" -> arrows (< value >), else a dropdown; "style":"dropdown" -> always a dropdown
 *   { "type": "number", "id": "scale", "label": "Scale", "value": 1.0, "min": 0.5, "max": 3, "step": 0.05,
 *     "text": "1.00x", "slider": true }      // text = how the value is shown; slider: true = slider, else arrows
 *   { "type": "stepper", "id": "freeze", "label": "Freeze", "text": "5 s" }   // only < > - the plugin decides the steps
 *   { "type": "meter", "id": "mic", "label": "Level", "value": 42, "mark": 50, "on": true, "text": "42 %" }
 *        a live level 0..100 as a bar like the game's input displays (display only); mark = an optional threshold line,
 *        on = the fill in green (e.g. "would send"); publish it again as often as it changes (30 times a second is fine)
 *   { "type": "text", "id": "name", "label": "Name", "value": "abc", "maxlen": 32 }
 *   { "type": "color", "id": "accent", "label": "Accent", "value": "#ff8800", "palette": ["#ff8800", "#00ff00"] }
 *   { "type": "key", "id": "toggle_key", "label": "Show/hide", "text": "F5" }  // click -> the player presses a key or a controller button
 *          drawn like the game's Options > Input: the label left, the binding centred in the right column. Optional "vk": the
 *          Windows key code, "pad": a controller button (a b x y lb rb up down left right view menu) -> MXB-UI shows the key /
 *          Xbox / PlayStation icon instead of "text" (text stays the fallback and the tooltip)
 *   { "type": "button", "id": "reset", "label": "Reset everything", "confirm": "Really reset?" }
 *   { "type": "link", "id": "docs", "label": "Documentation", "text": "github.com/..." }   // press event; open it yourself
 *
 * ---- Events (Poll), UTF-8 JSON, one per call ------------------------------------------------------------------------
 *   {"type":"open","page":"general"}   your plugin was chosen / the Plugins page or floating window opened (your last
 *                                      description is sent again by itself; lazy plugins publish the items of "page")
 *   {"type":"close"}                   the page or window was left, or another plugin was chosen (a good moment to save)
 *   {"type":"page","page":"radar"}     the player opened another page of yours (lazy plugins: publish its items)
 *   {"type":"set","id":"mode","value":2}         toggle (true/false), choice (index), number (value), text, color ("#rrggbb")
 *   {"type":"step","id":"freeze","dir":1}        stepper / number without slider: one step up (1) or down (-1)
 *   {"type":"press","id":"reset"}                button / link
 *   {"type":"bind","id":"toggle_key","key":"F5","vk":116}   key: the key the player pressed (Esc cancels = no event)
 *   {"type":"bind","id":"toggle_key","key":"Pad A","vk":0,"pad":"a","padbit":4096}   ... or a controller button (XInput bit) -
 *                                    plugins that only take keys ignore events with "padbit"
 *   {"type":"profile","index":1}                 profile chooser
 *   {"type":"action","id":"reset_page","page":"general"}   footer button
 *   {"type":"preview","on":true,"page":"radar"}   the floating window (riding, see below) shows this page: show the HUD it
 *                                    configures even if it is switched off, so the player sees the changes; "on":false = back to normal
 *                                    (order: open, preview on ... preview off, close - also when switching plugins in the window)
 *
 * Floating window: while riding the player opens the settings as a small window over the game (key, default F8, or
 * "Plugin settings" in the pause menu). The game keeps running and drawing, your HUD changes live with every event.
 *
 * Rules: Publish whenever your state changed (also after your own hotkeys) - the page always shows your last
 * description (toggles and arrows send the value next to the one you published last). Keep ids stable. Strings are
 * shown as text (no HTML). A description must be smaller than 2 MiB (a larger one is ignored, the previous stays);
 * at most 256 events wait per plugin (more are dropped). All functions are cheap and may be called from any thread;
 * the callback always runs on the game thread.
 */
#ifndef MXBUI_PLUGIN_API_H
#define MXBUI_PLUGIN_API_H

#ifdef _WIN32
#include <windows.h>
#include <string.h>
#endif

#define MXBUI_API_VERSION 2   /* 2: ShowWindow */

/* Event callback: h = your handle, event = JSON (below "Events"), user = your pointer from SetCallback. */
typedef void (*MXBUI_EventFn)(int h, const char* event, void* user);

typedef struct MXBUI_Api {
    int version;                                            /* MXBUI_API_VERSION of MXB-UI */
    /* id: [a-z0-9_-]{1,32}, unique per plugin; name/version/author (UTF-8, cut to 64/32/64 bytes, empty name = id):
       shown in the plugin dropdown and the version badge. Returns a handle > 0, or 0 on an invalid id.
       Registering the same id again returns the same handle and updates name/version/author. */
    int (*Register)(const char* id, const char* name, const char* version, const char* author);
    /* The current description (JSON above). Replaces the previous one; the page updates within a frame. */
    void (*Publish)(int handle, const char* json);
    /* Next event (JSON above) into buf: returns its length, 0 = no event, -n = buf too small (need n bytes including the
       terminating 0; the event stays). */
    int (*Poll)(int handle, char* buf, int size);
    /* 1 while the Plugins page or the floating window shows this plugin (build expensive descriptions only then). */
    int (*IsShown)(int handle);
    void (*Unregister)(int handle);
    /* Events are delivered by calling fn (on the game thread, once per frame at most 64) instead of being queued for
       Poll(). fn = NULL: back to Poll(). You may call Publish() inside fn. */
    void (*SetCallback)(int handle, MXBUI_EventFn fn, void* user);
    /* ---- version 2 (check api->version >= 2 before using these: an older MXB-UI has a shorter table) ---- */
    /* Asks MXB-UI to open its plugin window on your plugin, at the page with this id ("" or NULL: your first page) - e.g. a
       first-start setup page. MXB-UI opens it in the main menu, once nothing else is in front (its welcome dialog, an update
       question); a second request before it opened replaces the first. The player closes it like the F8 window. Returns 1 if
       taken. Use it rarely (first start, a setting that must be chosen) - not to advertise. */
    int (*ShowWindow)(int handle, const char* page);
} MXBUI_Api;

typedef const MXBUI_Api* (*MXBUI_GetApiFn)(int version);

/* Name and version of a plugin for the version badge, without Register(): MXBUI_PLUGIN_INFO("My Plugin", "1.2.0", "Me");
   at file level in one source file. It exports MXBUI_PluginInfoData, which MXB-UI looks for in every loaded .dlo. */
typedef struct MXBUI_PluginInfo {
    int size;                 /* sizeof(MXBUI_PluginInfo) */
    const char* name;
    const char* version;
    const char* author;
} MXBUI_PluginInfo;
#ifdef __cplusplus
#define MXBUI_PLUGIN_INFO(name, version, author) \
    extern "C" __declspec(dllexport) const MXBUI_PluginInfo MXBUI_PluginInfoData = { sizeof(MXBUI_PluginInfo), name, version, author }
#else
#define MXBUI_PLUGIN_INFO(name, version, author) \
    __declspec(dllexport) const MXBUI_PluginInfo MXBUI_PluginInfoData = { sizeof(MXBUI_PluginInfo), name, version, author }
#endif

/* ---- Updates through MXB-UI (no code needed) --------------------------------------------------------------------------
   A plugin that exports MXBUI_UpdateInfo is updated by MXB-UI: at every update check MXB-UI reads the text, fetches the
   plugin's update description, checks its signature, and offers the update in the same window as its own - the player ticks
   what to install ("Install selected" / "Later" / "Skip these versions"; Settings > Interface > Updates: channel Stable /
   Preview for all; since MXB-UI 1.1.3 "Plugin Updates" lets the player choose the channel for each plugin - a plugin without
   a "preview" address shows "Stable only" there). MXB-UI then downloads the ZIP, checks its SHA-256 and copies its top-level entries into the game's
   plugins folder - only the names listed in "files" (not mxb_htmlui*), never through a junction. A file the game has loaded
   (your .dlo) is renamed to <name>.old and the new one is used from the next game start (the player is told).
     MXBUI_UPDATE_INFO("{\"id\":\"myplugin\",\"name\":\"My Plugin\",\"version\":\"1.2.0\","
                       "\"stable\":\"https://example.com/myplugin/update.json\","
                       "\"preview\":\"https://example.com/myplugin/update-preview.json\","
                       "\"key\":\"<128 hex digits: your ECDSA P-256 public key, x then y>\","
                       "\"files\":[\"myplugin.dlo\",\"myplugin_data\"]}");
   id [a-z0-9_-]{1,32}; version x.y.z (the running version); stable / preview: https; preview optional (then Stable for
   both channels); key: required for every plugin but MXB-UI's own (empty = signed with MXB-UI's key).
   The update description (update.json) - flat JSON, signed: update.json.sig next to it = base64 of the 64-byte ECDSA P-256 /
   SHA-256 signature (r then s) over the exact bytes of update.json:
     {"version":"1.2.1","file":"myplugin-1.2.1.zip","sha256":"<hex of the ZIP>","size":123456,"notes":"What changed",
      "restart":true}
   "file" lies next to update.json. The ZIP holds the entries of "files" at its top level (myplugin.dlo, myplugin_data\...).
   "notes": what changed in this version - one point per line ("\n", or " | " between points). The update window lists them
   under your plugin's name and version ("What's new"), next to MXB-UI's own and other plugins' points: write them for players,
   short, and keep them in your own changelog (e.g. the points of the version's section in your CHANGELOG.md).
   "restart" (optional): true = this version needs the game restarted - shown in the window before installing.
   Restart or not - one central decision: after installing, MXB-UI shows ONE restart window ("Restart now" / "Later", naming
   every plugin concerned) if any installed plugin needs it: its description said "restart":true, a file the game has loaded
   (your .dlo) was replaced, or your plugin said so. To say so, export from your .dlo
       int MXBUI_UpdateApplied(const char* version)
   - called after your files were replaced (on a worker thread): return 0 = taken over while the game runs (hotload, no
   restart needed), 1 = the game must restart for it. Without the export: no restart unless one of the two reasons above.
   MXB-UI's own key and its tools: tools\Sign-Update.ps1. */
#ifdef __cplusplus
#define MXBUI_UPDATE_INFO(json) extern "C" __declspec(dllexport) const char MXBUI_UpdateInfo[] = json
#else
#define MXBUI_UPDATE_INFO(json) __declspec(dllexport) const char MXBUI_UpdateInfo[] = json
#endif

#ifdef _WIN32
/* Finds MXB-UI in the game process; if the game has not loaded it yet (plugins load in any order), loads it from the
   game's plugins folder (the game then uses the same module). NULL = not installed / too old. */
static inline const MXBUI_Api* MXBUI_Load(void) {
    HMODULE m = GetModuleHandleA("mxb_htmlui.dlo");
    if (!m && GetFileAttributesA("plugins\\mxb_htmlui.dlo") != INVALID_FILE_ATTRIBUTES) m = LoadLibraryA("plugins\\mxb_htmlui.dlo");
    MXBUI_GetApiFn get;
    const MXBUI_Api* api;
    if (!m) return NULL;
    get = (MXBUI_GetApiFn)(void*)GetProcAddress(m, "MXBUI_GetApi");
    if (!get) return NULL;
    api = get(MXBUI_API_VERSION);
    return (api && api->version >= MXBUI_API_VERSION) ? api : NULL;
}

/* Folders - the layout MXBMRP3 uses, so all plugins look alike:
     MXBUI_DataDir: <folder of your .dlo>\<name>_data\  what your installation brings (textures, fonts, defaults ...);
                    MXB-UI: plugins\mxb_htmlui_data\ (mxb-ui_data up to 0.11.3). Read it; the game may not be allowed to write there (C:\Program Files).
     MXBUI_UserDir: <savePath>\<name>\                  what the player changes (settings.ini, profiles, logs ...);
                    MXB-UI: <savePath>\mxb-ui\settings.ini. savePath = what the game passed to your Startup()
                    (Documents\PiBoSo\MX Bikes\): per Windows user, writable, kept on reinstall and Steam's file check.
   Both work without MXB-UI, return out (with a trailing backslash) or NULL (size below 16 or the path does not fit -
   give them MAX_PATH characters); MXBUI_UserDir creates the folder. */
static inline char* MXBUI_DataDir(const char* name, char* out, size_t size) {
    HMODULE self = NULL; DWORD n; char* slash; size_t b;
    if (!name || !*name || !out || size < 16) return NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(void*)&MXBUI_DataDir, &self)) return NULL;
    n = GetModuleFileNameA(self, out, (DWORD)size);
    if (n == 0 || n >= size || (slash = strrchr(out, '\\')) == NULL) return NULL;
    b = strlen(name);
    if ((size_t)(slash - out) + 1 + b + 7 > size) return NULL;                    /* "\" + name + "_data\" + NUL */
    memcpy(slash + 1, name, b); memcpy(slash + 1 + b, "_data\\", 7);
    return out;
}
static inline char* MXBUI_UserDir(const char* savePath, const char* name, char* out, size_t size) {
    size_t a, b, c;
    if (!savePath || !name || !*name || !out) return NULL;
    a = strlen(savePath); b = strlen(name);
    c = a + ((a && savePath[a - 1] != '\\' && savePath[a - 1] != '/') ? 1 : 0);   /* save path + separator */
    if (c + b + 2 > size) return NULL;
    memcpy(out, savePath, a); if (c > a) out[a] = '\\';
    memcpy(out + c, name, b); out[c + b] = 0;
    CreateDirectoryA(out, NULL);
    out[c + b] = '\\'; out[c + b + 1] = 0;
    return out;
}
#endif

#endif /* MXBUI_PLUGIN_API_H */
