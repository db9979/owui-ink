// SPDX-License-Identifier: MIT
// Emscripten-Bibliothek: dünne Brücke von C++ (device_main.cc) zur Seite (device.js, Objekt Module.dev).
addToLibrary({
  js_http_send__deps: ['$UTF8ToString'],
  js_http_send: (id, method, url, headers, body, len) =>
    Module.dev.httpSend(id, UTF8ToString(method), UTF8ToString(url), UTF8ToString(headers),
                        HEAPU8.slice(body, body + len)),
  js_http_cancel: (id) => Module.dev.httpCancel(id),
  js_audio_enqueue: (data, len) => Module.dev.audioEnqueue(HEAPU8.slice(data, data + len)),
  js_audio_stop: () => Module.dev.audioStop(),
  js_audio_busy: () => (Module.dev.audioBusy() ? 1 : 0),
  js_audio_pending: () => (Module.dev.audioPending ? Module.dev.audioPending() : 0),
  js_mic_start: () => Module.dev.micStart(),
  js_mic_stop: () => Module.dev.micStop(),
  js_mic_copy: (dst) => HEAPU8.set(Module.dev.micTake(), dst),
  js_haptic: (ms) => Module.dev.haptic(ms),
  js_present: (fb, stride, x, y, w, h, mode) => Module.dev.present(HEAPU8, fb, stride, x, y, w, h, mode),
  js_storage_get__deps: ['$UTF8ToString', '$stringToNewUTF8'],
  js_storage_get: (key) => {
    const v = Module.dev.storageGet(UTF8ToString(key));
    return v == null ? 0 : stringToNewUTF8(v);
  },
  js_storage_set__deps: ['$UTF8ToString'],
  js_storage_set: (key, value) => Module.dev.storageSet(UTF8ToString(key), UTF8ToString(value)),
  js_changed: () => Module.dev.changed(),
  js_volume: (v) => Module.dev.setVolume(v),
  js_frontlight: (level, warmth) => Module.dev.setFrontlight(level, warmth),
  js_standby: (on) => Module.dev.setStandby(on),
  js_power_off: () => Module.dev.powerOff(),
  js_restart: () => Module.dev.restart(),
});
