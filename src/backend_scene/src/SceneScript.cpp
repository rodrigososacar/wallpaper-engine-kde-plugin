#include "SceneScript.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <unordered_map>

#include "quickjs.h"

#include "Fs/VFS.h"
#include "Scene/SceneCamera.h"
#include "Scene/SceneNode.h"
#include "SpriteAnimation.hpp"
#include "TextLayer.hpp"
#include "Utils/Logging.h"

using namespace wallpaper;

namespace
{

// JS glue that emulates the parts of Wallpaper Engine's SceneScript API
// used by common wallpapers (clocks, dates, toggles, drag & drop).
constexpr const char* Prelude = R"JS(
'use strict';
globalThis.console = {
    log: (...a) => __native_log(0, a.map(String).join(' ')),
    info: (...a) => __native_log(0, a.map(String).join(' ')),
    warn: (...a) => __native_log(1, a.map(String).join(' ')),
    error: (...a) => __native_log(1, a.map(String).join(' ')),
};
globalThis.shared = {};
globalThis.engine = {
    frametime: 0, runtime: 0, timeOfDay: 0,
    screenResolution: new Vec2(__ortho_w, __ortho_h),
    canvasSize: new Vec2(__ortho_w, __ortho_h),
    userProperties: {},
    AUDIO_RESOLUTION_16: 16, AUDIO_RESOLUTION_32: 32, AUDIO_RESOLUTION_64: 64,
    registerAudioBuffers(r) {
        r = r || 16;
        return { left: new Float32Array(r), right: new Float32Array(r),
                 average: new Float32Array(r), resolution: r };
    },
    isDesktopDevice() { return true; }, isMobileDevice() { return false; },
    isWallpaper() { return true; }, isScreensaver() { return false; },
    isRunningInEditor() { return false; }, isPortrait() { return false; },
    openUserShortcut() {},
};
globalThis.localStorage = {
    LOCATION_GLOBAL: 0, LOCATION_SCREEN: 1,
    get(k) { const v = __ls_get(String(k)); return v === null ? null : JSON.parse(v); },
    set(k, v) { __ls_set(String(k), JSON.stringify(v === undefined ? null : v)); },
    delete(k) { __ls_delete(String(k)); },
    clear() { __ls_clear(); },
};
globalThis.input = {
    cursorWorldPosition: new Vec3(0, 0, 0),
    cursorScreenPosition: new Vec2(0, 0),
    cursorLeftDown: false,
};
globalThis.createScriptProperties = function () {
    const defs = {};
    const b = {};
    const add = (o) => { if (o && o.name !== undefined) defs[o.name] = o.value; return b; };
    for (const k of ['addCheckbox', 'addSlider', 'addText', 'addTextInput', 'addCombo',
                     'addColor', 'addFile', 'addDirectory', 'addGroup'])
        b[k] = add;
    b.finish = () => {
        const r = Object.assign({}, defs);
        const ov = globalThis.__scriptPropOverrides || {};
        for (const k in ov) {
            let v = ov[k];
            if (v !== null && typeof v === 'object' && 'value' in v) v = v.value;
            r[k] = v;
        }
        return r;
    };
    return b;
};
const __toVec3 = (v) => (v instanceof Vec3) ? v : new Vec3(v.x || 0, v.y || 0, v.z || 0);
class __Layer {
    constructor(i, d) {
        this.__i = i;
        this.name = d.name;
        this.__origin = new Vec3(d.origin[0], d.origin[1], d.origin[2]);
        this.__scale = new Vec3(d.scale[0], d.scale[1], d.scale[2]);
        this.__angles = new Vec3(d.angles[0], d.angles[1], d.angles[2]);
        this.size = new Vec2(d.size[0], d.size[1]);
        this.alpha = d.alpha;
        this.visible = d.visible;
    }
    get origin() { return this.__origin.copy(); }
    set origin(v) { this.__origin = __toVec3(v).copy(); __layer_xform(this.__i, 0, this.__origin.x, this.__origin.y, this.__origin.z); }
    get scale() { return this.__scale.copy(); }
    set scale(v) { this.__scale = __toVec3(v).copy(); __layer_xform(this.__i, 1, this.__scale.x, this.__scale.y, this.__scale.z); }
    get angles() { return this.__angles.copy(); }
    set angles(v) { this.__angles = __toVec3(v).copy(); __layer_xform(this.__i, 2, this.__angles.x, this.__angles.y, this.__angles.z); }
    get text() { return __layer_text(this.__i, undefined); }
    set text(v) { __layer_text(this.__i, String(v)); }
    getTextureAnimation() {
        const i = this.__i;
        return {
            pause() { __anim(i, 0, 0); }, play() { __anim(i, 1, 0); }, stop() { __anim(i, 2, 0); },
            setFrame(f) { __anim(i, 3, f); }, getFrame() { return __anim(i, 4, 0); },
            get frameCount() { return __anim(i, 5, 0); }, getFrameCount() { return __anim(i, 5, 0); },
            isPlaying() { return !!__anim(i, 6, 0); },
            get rate() { return __anim(i, 8, 0); }, set rate(r) { __anim(i, 7, r); },
        };
    }
    getAnimation() { return this.getTextureAnimation(); }
}
globalThis.__layers = [];
globalThis.__layersByName = {};
globalThis.__makeLayer = (i, d) => {
    const l = new __Layer(i, d);
    __layers[i] = l;
    if (!(d.name in __layersByName)) __layersByName[d.name] = l;
    return l;
};
globalThis.thisScene = {
    getLayer(n) { return __layersByName[n] || null; },
    enumerateLayers() { return __layers.slice(); },
    getLayerCount() { return __layers.length; },
};
globalThis.__setCursor = (x, y, sx, sy, down) => {
    input.cursorWorldPosition = new Vec3(x, y, 0);
    input.cursorScreenPosition = new Vec2(sx, sy);
    input.cursorLeftDown = down;
};
globalThis.__cursorEvent = (x, y) => ({
    worldPosition: new Vec3(x, y, 0),
    localPosition: new Vec3(0, 0, 0),
    button: 0,
});
globalThis.__vecToArr = (v) => [v.x || 0, v.y || 0, v.z || 0];
globalThis.__propValue = (name, json, i) => {
    const l = __layers[i];
    if (name === 'origin') return l.origin;
    if (name === 'scale') return l.scale;
    if (name === 'angles') return l.angles;
    if (name === 'text') return l.text;
    let v = JSON.parse(json);
    if (typeof v === 'string' && /^-?[\d.e+-]+( -?[\d.e+-]+){1,3}$/.test(v)) {
        const p = v.split(' ').map(Number);
        if (p.length === 3) return new Vec3(p[0], p[1], p[2]);
        if (p.length === 2) return new Vec2(p[0], p[1]);
    }
    return v;
};
)JS";

const std::unordered_map<std::string, std::string> WEModules {
    { "WEMath", "/assets/scripts/jsmodules/wemath.js" },
    { "WEVector", "/assets/scripts/jsmodules/wevector.js" },
    { "WEColor", "/assets/scripts/jsmodules/wecolor.js" },
};

std::string CacheDir() {
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    std::filesystem::path p;
    if (xdg && *xdg)
        p = xdg;
    else if (const char* home = std::getenv("HOME"))
        p = std::filesystem::path(home) / ".cache";
    else
        return {};
    return (p / "wescene-renderer" / "localstorage").string();
}

double TimeOfDay() {
    std::time_t t = std::time(nullptr);
    std::tm     lt {};
    localtime_r(&t, &lt);
    return ((lt.tm_hour * 60 + lt.tm_min) * 60 + lt.tm_sec) / 86400.0;
}

} // namespace

struct SceneScriptRuntime::Impl {
    std::vector<ScriptLayerDesc>                 layers;
    std::string                                  scene_id;
    std::array<i32, 2>                           ortho;
    std::string                                  base_classes;
    std::unordered_map<std::string, std::string> module_src;

    JSRuntime* rt { nullptr };
    JSContext* ctx { nullptr };
    bool       inited { false };
    bool       failed { false };

    struct Script {
        usize   layer { 0 };
        usize   prop { 0 };
        JSValue ns { JS_UNDEFINED };
        JSValue fn_update { JS_UNDEFINED };
        JSValue fn_init { JS_UNDEFINED };
        JSValue fn_down { JS_UNDEFINED };
        JSValue fn_up { JS_UNDEFINED };
        JSValue fn_click { JS_UNDEFINED };
        JSValue fn_move { JS_UNDEFINED };
        int     errors { 0 };
        bool    active { true };
    };
    std::vector<Script>  scripts;
    std::vector<JSValue> layer_objs;

    // input, written from the UI thread
    std::mutex mouse_mutex;
    struct MouseEv {
        float nx, ny;
        bool  pressed;
    };
    std::vector<MouseEv> mouse_events;
    float                mouse_nx { 0.5f }, mouse_ny { 0.5f };
    bool                 mouse_down { false };
    i64                  pressed_layer { -1 };

    double runtime { 0.0 };
    Scene* scene { nullptr };

    nlohmann::json local_storage = nlohmann::json::object();
    std::string    ls_path;
    bool           ls_dirty { false };
    double         ls_save_timer { 0.0 };

    // ---------------------------------------------------------------------
    void logException(Script* s) {
        JSValue     exc = JS_GetException(ctx);
        const char* msg = JS_ToCString(ctx, exc);
        std::string stack;
        if (JS_IsObject(exc)) {
            JSValue st = JS_GetPropertyStr(ctx, exc, "stack");
            if (! JS_IsUndefined(st)) {
                const char* c = JS_ToCString(ctx, st);
                if (c) stack = c;
                JS_FreeCString(ctx, c);
            }
            JS_FreeValue(ctx, st);
        }
        std::string where;
        if (s) where = layers[s->layer].name + "." + layers[s->layer].props[s->prop].name;
        LOG_ERROR("scenescript %s: %s %s", where.c_str(), msg ? msg : "?", stack.c_str());
        JS_FreeCString(ctx, msg);
        JS_FreeValue(ctx, exc);
        if (s && ++s->errors > 10) {
            s->active = false;
            LOG_ERROR("scenescript %s disabled after repeated errors", where.c_str());
        }
    }

    void runJobs() {
        JSContext* c;
        while (JS_ExecutePendingJob(rt, &c) > 0) {
        }
    }

    bool evalGlobal(const std::string& src, const char* name) {
        JSValue r = JS_Eval(ctx, src.c_str(), src.size(), name, JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(r)) {
            logException(nullptr);
            return false;
        }
        JS_FreeValue(ctx, r);
        return true;
    }

    JSValue global(const char* name) {
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue v = JS_GetPropertyStr(ctx, g, name);
        JS_FreeValue(ctx, g);
        return v;
    }
    void setGlobal(const char* name, JSValue v) {
        JSValue g = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, g, name, v);
        JS_FreeValue(ctx, g);
    }
    JSValue parseJson(const std::string& s) {
        return JS_ParseJSON(ctx, s.c_str(), s.size(), "<json>");
    }

    // call fn(args) with thisLayer set; returns owned value or JS_EXCEPTION
    JSValue call(Script& s, JSValue fn, int argc, JSValue* argv) {
        setGlobal("thisLayer", JS_DupValue(ctx, layer_objs[s.layer]));
        setGlobal("thisObject", JS_DupValue(ctx, layer_objs[s.layer]));
        JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, argc, argv);
        if (JS_IsException(r)) logException(&s);
        runJobs();
        return r;
    }

    // ---------------------------------------------------------------------
    static Impl* self(JSContext* c) { return static_cast<Impl*>(JS_GetContextOpaque(c)); }

    static JSValue js_log(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        if (argc < 2) return JS_UNDEFINED;
        int32_t lvl = 0;
        JS_ToInt32(c, &lvl, argv[0]);
        const char* m = JS_ToCString(c, argv[1]);
        if (lvl > 0)
            LOG_ERROR("scenescript: %s", m ? m : "");
        else
            LOG_INFO("scenescript: %s", m ? m : "");
        JS_FreeCString(c, m);
        return JS_UNDEFINED;
    }
    static JSValue js_ls_get(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto*       s = self(c);
        const char* k = argc > 0 ? JS_ToCString(c, argv[0]) : nullptr;
        if (! k) return JS_NULL;
        JSValue r = JS_NULL;
        if (s->local_storage.contains(k)) {
            std::string v = s->local_storage.at(k).dump();
            r             = JS_NewString(c, v.c_str());
        }
        JS_FreeCString(c, k);
        return r;
    }
    static JSValue js_ls_set(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto* s = self(c);
        if (argc < 2) return JS_UNDEFINED;
        const char* k = JS_ToCString(c, argv[0]);
        const char* v = JS_ToCString(c, argv[1]);
        if (k && v) {
            auto j = nlohmann::json::parse(v, nullptr, false);
            if (! j.is_discarded()) {
                s->local_storage[k] = j;
                s->ls_dirty         = true;
            }
        }
        JS_FreeCString(c, k);
        JS_FreeCString(c, v);
        return JS_UNDEFINED;
    }
    static JSValue js_ls_delete(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto*       s = self(c);
        const char* k = argc > 0 ? JS_ToCString(c, argv[0]) : nullptr;
        if (k) {
            s->local_storage.erase(k);
            s->ls_dirty = true;
        }
        JS_FreeCString(c, k);
        return JS_UNDEFINED;
    }
    static JSValue js_ls_clear(JSContext* c, JSValueConst, int, JSValueConst*) {
        auto* s          = self(c);
        s->local_storage = nlohmann::json::object();
        s->ls_dirty      = true;
        return JS_UNDEFINED;
    }
    static JSValue js_layer_text(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto*   s   = self(c);
        int32_t idx = -1;
        if (argc < 1 || JS_ToInt32(c, &idx, argv[0]) < 0 || idx < 0 ||
            (usize)idx >= s->layers.size())
            return JS_UNDEFINED;
        auto& tl = s->layers[(usize)idx].text;
        if (! tl) return JS_UNDEFINED;
        if (argc > 1 && ! JS_IsUndefined(argv[1])) {
            const char* t = JS_ToCString(c, argv[1]);
            if (t) tl->SetText(t);
            JS_FreeCString(c, t);
            return JS_UNDEFINED;
        }
        return JS_NewString(c, tl->text().c_str());
    }
    SpriteControl* spriteControl(usize idx) {
        if (! scene) return nullptr;
        auto it = scene->spriteControls.find(layers[idx].id);
        return it == scene->spriteControls.end() ? nullptr : it->second.get();
    }
    static JSValue js_anim(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto*   s   = self(c);
        int32_t idx = -1, op = 0;
        double  arg = 0;
        if (argc < 3) return JS_UNDEFINED;
        JS_ToInt32(c, &idx, argv[0]);
        JS_ToInt32(c, &op, argv[1]);
        JS_ToFloat64(c, &arg, argv[2]);
        if (idx < 0 || (usize)idx >= s->layers.size()) return JS_UNDEFINED;
        auto* sc = s->spriteControl((usize)idx);
        if (! sc) return JS_NewInt32(c, 0);
        switch (op) {
        case 0: sc->paused = true; break;
        case 1: sc->paused = false; break;
        case 2:
            sc->paused = true;
            sc->frame  = 0;
            sc->seq++;
            break;
        case 3: {
            i32 n = sc->numFrames.load();
            i32 f = (i32)arg;
            if (n > 0) f = ((f % n) + n) % n;
            sc->frame   = f;
            sc->current = f;
            sc->seq++;
            break;
        }
        case 4: return JS_NewInt32(c, sc->current.load());
        case 5: return JS_NewInt32(c, sc->numFrames.load());
        case 6: return JS_NewBool(c, ! sc->paused.load());
        case 7: sc->rate = (float)arg; break;
        case 8: return JS_NewFloat64(c, sc->rate.load());
        default: break;
        }
        return JS_UNDEFINED;
    }
    void findNodes(SceneNode& n, i32 id, std::vector<SceneNode*>& out) {
        if (n.ID() == id) out.push_back(&n);
        for (auto& ch : n.GetChildren()) findNodes(*ch, id, out);
    }
    static JSValue js_layer_xform(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
        auto*   s   = self(c);
        int32_t idx = -1, kind = 0;
        double  v[3] {};
        if (argc < 5) return JS_UNDEFINED;
        JS_ToInt32(c, &idx, argv[0]);
        JS_ToInt32(c, &kind, argv[1]);
        for (int i = 0; i < 3; i++) JS_ToFloat64(c, &v[i], argv[2 + i]);
        if (idx < 0 || (usize)idx >= s->layers.size()) return JS_UNDEFINED;
        auto&                l = s->layers[(usize)idx];
        std::array<float, 3> nv { (float)v[0], (float)v[1], (float)v[2] };
        std::array<float, 3>* field = kind == 0 ? &l.origin : (kind == 1 ? &l.scale : &l.angles);
        if (*field == nv) return JS_UNDEFINED;
        *field = nv;
        if (s->scene && s->scene->sceneGraph) {
            std::vector<SceneNode*> nodes;
            s->findNodes(*s->scene->sceneGraph, l.id, nodes);
            Eigen::Vector3f ev(nv[0], nv[1], nv[2]);
            for (auto* n : nodes) {
                if (kind == 0)
                    n->SetTranslate(ev);
                else if (kind == 1)
                    n->SetScale(ev);
                else
                    n->SetRotation(ev);
            }
        }
        return JS_UNDEFINED;
    }

    static char* normalizeModule(JSContext* c, const char*, const char* name, void*) {
        return js_strdup(c, name);
    }
    static JSModuleDef* loadModule(JSContext* c, const char* name, void*) {
        auto* s  = self(c);
        auto  it = s->module_src.find(name);
        if (it == s->module_src.end()) {
            JS_ThrowReferenceError(c, "module not found: %s", name);
            return nullptr;
        }
        JSValue fn = JS_Eval(c,
                             it->second.c_str(),
                             it->second.size(),
                             name,
                             JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(fn)) return nullptr;
        auto* m = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(fn));
        JS_FreeValue(c, fn);
        return m;
    }

    // ---------------------------------------------------------------------
    void loadLocalStorage() {
        auto dir = CacheDir();
        if (dir.empty()) return;
        ls_path = dir + "/" + scene_id + ".json";
        std::ifstream f(ls_path);
        if (! f) return;
        auto j = nlohmann::json::parse(f, nullptr, false);
        if (j.is_object()) local_storage = j;
    }
    void saveLocalStorage() {
        if (ls_path.empty() || ! ls_dirty) return;
        ls_dirty = false;
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(ls_path).parent_path(), ec);
        std::ofstream f(ls_path, std::ios::trunc);
        if (f) f << local_storage.dump();
    }

    bool init() {
        rt = JS_NewRuntime();
        if (! rt) return false;
        JS_SetMemoryLimit(rt, 64 * 1024 * 1024);
        ctx = JS_NewContext(rt);
        if (! ctx) return false;
        JS_SetContextOpaque(ctx, this);
        JS_SetModuleLoaderFunc(rt, normalizeModule, loadModule, this);

        auto addFn = [this](const char* name, JSCFunction* fn, int n) {
            setGlobal(name, JS_NewCFunction(ctx, fn, name, n));
        };
        addFn("__native_log", js_log, 2);
        addFn("__ls_get", js_ls_get, 1);
        addFn("__ls_set", js_ls_set, 2);
        addFn("__ls_delete", js_ls_delete, 1);
        addFn("__ls_clear", js_ls_clear, 0);
        addFn("__layer_text", js_layer_text, 2);
        addFn("__anim", js_anim, 3);
        addFn("__layer_xform", js_layer_xform, 5);
        setGlobal("__ortho_w", JS_NewInt32(ctx, ortho[0]));
        setGlobal("__ortho_h", JS_NewInt32(ctx, ortho[1]));

        if (base_classes.empty()) {
            LOG_ERROR("scenescript: baseclasses.js not found in assets");
            return false;
        }
        if (! evalGlobal(base_classes +
                             "\n;globalThis.Vec2=Vec2;globalThis.Vec3=Vec3;globalThis.Vec4=Vec4;"
                             "globalThis.Mat3=Mat3;",
                         "baseclasses.js"))
            return false;
        if (! evalGlobal(Prelude, "prelude.js")) return false;

        loadLocalStorage();

        // layer objects
        JSValue make = global("__makeLayer");
        for (usize i = 0; i < layers.size(); i++) {
            const auto&    l = layers[i];
            nlohmann::json d {
                { "name", l.name },       { "origin", l.origin }, { "scale", l.scale },
                { "angles", l.angles },   { "size", l.size },     { "alpha", l.alpha },
                { "visible", l.visible },
            };
            JSValue args[2] { JS_NewInt32(ctx, (int32_t)i), parseJson(d.dump()) };
            JSValue obj = JS_Call(ctx, make, JS_UNDEFINED, 2, args);
            JS_FreeValue(ctx, args[1]);
            if (JS_IsException(obj)) {
                logException(nullptr);
                obj = JS_NewObject(ctx);
            }
            layer_objs.push_back(obj);
        }
        JS_FreeValue(ctx, make);

        // compile property scripts
        for (usize li = 0; li < layers.size(); li++) {
            for (usize pi = 0; pi < layers[li].props.size(); pi++) {
                auto&       p    = layers[li].props[pi];
                std::string name = "layer" + std::to_string(layers[li].id) + "_" + p.name + ".js";
                setGlobal("__scriptPropOverrides", parseJson(p.scriptproperties.dump()));
                setGlobal("thisLayer", JS_DupValue(ctx, layer_objs[li]));
                setGlobal("thisObject", JS_DupValue(ctx, layer_objs[li]));
                JSValue fn = JS_Eval(ctx,
                                     p.source.c_str(),
                                     p.source.size(),
                                     name.c_str(),
                                     JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
                if (JS_IsException(fn)) {
                    logException(nullptr);
                    continue;
                }
                auto*   m   = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(fn));
                JSValue res = JS_EvalFunction(ctx, fn);
                runJobs();
                if (JS_IsException(res)) {
                    logException(nullptr);
                    continue;
                }
                bool rejected = JS_PromiseState(ctx, res) == JS_PROMISE_REJECTED;
                if (rejected) {
                    JSValue     reason = JS_PromiseResult(ctx, res);
                    const char* m2     = JS_ToCString(ctx, reason);
                    LOG_ERROR("scenescript %s: %s", name.c_str(), m2 ? m2 : "?");
                    JS_FreeCString(ctx, m2);
                    JS_FreeValue(ctx, reason);
                }
                JS_FreeValue(ctx, res);
                if (rejected) continue;

                Script s;
                s.layer      = li;
                s.prop       = pi;
                s.ns         = JS_GetModuleNamespace(ctx, m);
                auto getFn   = [&](const char* n) {
                    JSValue f = JS_GetPropertyStr(ctx, s.ns, n);
                    if (! JS_IsFunction(ctx, f)) {
                        JS_FreeValue(ctx, f);
                        return JS_UNDEFINED;
                    }
                    return f;
                };
                s.fn_update = getFn("update");
                s.fn_init   = getFn("init");
                s.fn_down   = getFn("cursorDown");
                s.fn_up     = getFn("cursorUp");
                s.fn_click  = getFn("cursorClick");
                s.fn_move   = getFn("cursorMove");
                scripts.push_back(s);
            }
        }
        setGlobal("__scriptPropOverrides", JS_UNDEFINED);
        LOG_INFO("scenescript: %zu scripts loaded", scripts.size());

        // init()
        for (auto& s : scripts) {
            if (JS_IsUndefined(s.fn_init)) continue;
            JSValue v = propValue(s);
            JSValue r = call(s, s.fn_init, 1, &v);
            JS_FreeValue(ctx, v);
            applyResult(s, r);
        }
        return true;
    }

    JSValue propValue(Script& s) {
        auto&   p  = layers[s.layer].props[s.prop];
        JSValue fn = global("__propValue");
        JSValue args[3] { JS_NewString(ctx, p.name.c_str()),
                          JS_NewString(ctx, p.value.dump().c_str()),
                          JS_NewInt32(ctx, (int32_t)s.layer) };
        JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 3, args);
        for (auto& a : args) JS_FreeValue(ctx, a);
        JS_FreeValue(ctx, fn);
        if (JS_IsException(r)) {
            logException(&s);
            return JS_UNDEFINED;
        }
        return r;
    }

    void applyResult(Script& s, JSValue r) {
        if (JS_IsException(r) || JS_IsUndefined(r)) {
            JS_FreeValue(ctx, r);
            return;
        }
        auto&       l    = layers[s.layer];
        const auto& name = l.props[s.prop].name;
        JSValue     lo   = layer_objs[s.layer];
        if (name == "text") {
            if (l.text) {
                const char* t = JS_ToCString(ctx, r);
                if (t) l.text->SetText(t);
                JS_FreeCString(ctx, t);
            }
        } else if (name == "origin" || name == "scale" || name == "angles") {
            JS_SetPropertyStr(ctx, lo, name.c_str(), JS_DupValue(ctx, r));
        } else if (name == "alpha") {
            double a = 1.0;
            if (JS_ToFloat64(ctx, &a, r) == 0) l.alpha = (float)a;
        } else if (name == "visible") {
            l.visible = JS_ToBool(ctx, r);
        }
        JS_FreeValue(ctx, r);
    }

    std::array<float, 2> toWorld(float nx, float ny) {
        double w = ortho[0], h = ortho[1];
        if (scene && scene->cameras.count("global")) {
            auto& cam = *scene->cameras.at("global");
            w         = cam.Width();
            h         = cam.Height();
        }
        return { (float)(ortho[0] * 0.5 + (nx - 0.5) * w), (float)(ortho[1] * 0.5 + (0.5 - ny) * h) };
    }

    bool hasCursorFns(usize li) const {
        for (auto& s : scripts)
            if (s.layer == li && s.active &&
                (! JS_IsUndefined(s.fn_down) || ! JS_IsUndefined(s.fn_up) ||
                 ! JS_IsUndefined(s.fn_click)))
                return true;
        return false;
    }

    i64 hitTest(float x, float y) {
        for (i64 i = (i64)layers.size() - 1; i >= 0; i--) {
            auto& l = layers[(usize)i];
            if (! l.visible || ! hasCursorFns((usize)i)) continue;
            float hw = std::abs(l.size[0] * l.scale[0]) * 0.5f;
            float hh = std::abs(l.size[1] * l.scale[1]) * 0.5f;
            if (std::abs(x - l.origin[0]) <= hw && std::abs(y - l.origin[1]) <= hh) return i;
        }
        return -1;
    }

    void dispatch(i64 li, const char* which, float x, float y) {
        if (li < 0) return;
        JSValue mk = global("__cursorEvent");
        for (auto& s : scripts) {
            if (s.layer != (usize)li || ! s.active) continue;
            JSValue fn = std::string_view(which) == "down"
                             ? s.fn_down
                             : (std::string_view(which) == "up"
                                    ? s.fn_up
                                    : (std::string_view(which) == "click" ? s.fn_click : s.fn_move));
            if (JS_IsUndefined(fn)) continue;
            JSValue args[2] { JS_NewFloat64(ctx, x), JS_NewFloat64(ctx, y) };
            JSValue ev = JS_Call(ctx, mk, JS_UNDEFINED, 2, args);
            JSValue r  = call(s, fn, 1, &ev);
            JS_FreeValue(ctx, ev);
            JS_FreeValue(ctx, r);
        }
        JS_FreeValue(ctx, mk);
    }

    void update(Scene& sc, double ft) {
        scene = &sc;
        if (failed) return;
        if (! inited) {
            inited = true;
            if (! init()) {
                failed = true;
                LOG_ERROR("scenescript: init failed, scripts disabled");
                return;
            }
        }
        runtime += ft;

        // engine values
        {
            JSValue e = global("engine");
            JS_SetPropertyStr(ctx, e, "frametime", JS_NewFloat64(ctx, ft));
            JS_SetPropertyStr(ctx, e, "runtime", JS_NewFloat64(ctx, runtime));
            JS_SetPropertyStr(ctx, e, "timeOfDay", JS_NewFloat64(ctx, TimeOfDay()));
            JS_FreeValue(ctx, e);
        }

        // input
        std::vector<MouseEv> evs;
        float                nx, ny;
        {
            std::lock_guard<std::mutex> lock(mouse_mutex);
            evs.swap(mouse_events);
            nx = mouse_nx;
            ny = mouse_ny;
        }
        {
            auto    wp = toWorld(nx, ny);
            JSValue fn = global("__setCursor");
            JSValue args[5] { JS_NewFloat64(ctx, wp[0]),
                              JS_NewFloat64(ctx, wp[1]),
                              JS_NewFloat64(ctx, nx * ortho[0]),
                              JS_NewFloat64(ctx, ny * ortho[1]),
                              JS_NewBool(ctx, mouse_down) };
            JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 5, args);
            JS_FreeValue(ctx, r);
            JS_FreeValue(ctx, fn);
            if (pressed_layer >= 0) dispatch(pressed_layer, "move", wp[0], wp[1]);
        }
        for (auto& ev : evs) {
            auto wp = toWorld(ev.nx, ev.ny);
            if (ev.pressed) {
                mouse_down    = true;
                pressed_layer = hitTest(wp[0], wp[1]);
                dispatch(pressed_layer, "down", wp[0], wp[1]);
            } else {
                mouse_down = false;
                i64 hit    = hitTest(wp[0], wp[1]);
                dispatch(pressed_layer, "up", wp[0], wp[1]);
                if (hit >= 0 && hit == pressed_layer) dispatch(hit, "click", wp[0], wp[1]);
                pressed_layer = -1;
            }
        }

        // update()
        for (auto& s : scripts) {
            if (! s.active || JS_IsUndefined(s.fn_update)) continue;
            JSValue v = propValue(s);
            JSValue r = call(s, s.fn_update, 1, &v);
            JS_FreeValue(ctx, v);
            applyResult(s, r);
        }

        ls_save_timer += ft;
        if (ls_save_timer > 1.0) {
            ls_save_timer = 0;
            saveLocalStorage();
        }
    }

    ~Impl() {
        saveLocalStorage();
        if (ctx) {
            for (auto& s : scripts) {
                for (JSValue v : { s.ns,
                                   s.fn_update,
                                   s.fn_init,
                                   s.fn_down,
                                   s.fn_up,
                                   s.fn_click,
                                   s.fn_move })
                    JS_FreeValue(ctx, v);
            }
            for (auto& v : layer_objs) JS_FreeValue(ctx, v);
            JS_FreeContext(ctx);
        }
        if (rt) JS_FreeRuntime(rt);
    }
};

SceneScriptRuntime::SceneScriptRuntime(std::vector<ScriptLayerDesc> layers, fs::VFS& vfs,
                                       std::string scene_id, std::array<i32, 2> ortho)
    : m_impl(std::make_unique<Impl>()) {
    m_impl->layers   = std::move(layers);
    m_impl->scene_id = std::move(scene_id);
    m_impl->ortho    = ortho;
    m_impl->base_classes =
        fs::GetFileContent(vfs, "/assets/scripts/jsclasses/baseclasses.js");
    for (auto& [name, path] : WEModules) {
        auto src = fs::GetFileContent(vfs, path);
        if (! src.empty()) m_impl->module_src[name] = src;
    }
}

SceneScriptRuntime::~SceneScriptRuntime() = default;

void SceneScriptRuntime::Update(Scene& scene, double frametime) {
    m_impl->update(scene, frametime);
}

void SceneScriptRuntime::MouseMove(float nx, float ny) {
    std::lock_guard<std::mutex> lock(m_impl->mouse_mutex);
    m_impl->mouse_nx = nx;
    m_impl->mouse_ny = ny;
}

void SceneScriptRuntime::MouseButton(float nx, float ny, bool pressed) {
    std::lock_guard<std::mutex> lock(m_impl->mouse_mutex);
    m_impl->mouse_nx = nx;
    m_impl->mouse_ny = ny;
    m_impl->mouse_events.push_back({ nx, ny, pressed });
}
