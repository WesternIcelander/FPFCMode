// Clickable-UI listing and clicking for the command socket.
//
// "Clickable" is what Unity's EventSystem would click: a MonoBehaviour that implements
// IPointerClickHandler (Button, Toggle, HMUI SelectableCell / TableCell, ...), or
// IPointerDownHandler on a Selectable / HMUI.Interactable (Slider, Scrollbar, AlphabetScrollbar).
// A bare Selectable has no action and is skipped.
//
// "Visible" (no raycasts, as Siggi asked): the component is active and enabled in the hierarchy
// (FindObjectsOfType only returns active objects, then isActiveAndEnabled), its Canvas is enabled,
// and the combined alpha of the enabled CanvasGroups above it is above zero (HMUI fades views
// with CanvasGroup alpha), and its centre isn't clipped away by an enabled RectMask2D / Mask above
// it (scroll views and the level-pack grid hide their off-view rows that way). It may still be off
// screen or behind another panel.
//
// HMUI curves its canvases: CurvedCanvasSettings (on the canvas or its root canvas) bends the flat
// canvas around a cylinder of radius R, and VRGraphicRaycaster hits the curved surface. Screen
// positions and aiming use the curved point; mask clipping uses the flat one.
//
// Clicking aims the FPFC camera at the element (the menu pointer is the screen centre), waits for
// the pointer to hover it, then holds the left mouse button for a few frames through the
// Input.GetMouseButton icall replacement in src/input.c. That is the same path as R2 or a mouse.

#include "ui.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bridge/il2cpp_bridge.h"
#include "input.h"
#include "log.h"

typedef struct { float x, y, z; } Vec3;
typedef struct { float x, y, w, h; } Rect;
typedef struct { float x, y, z, w; } Quat;

#define MOUSELOOK_CHARACTER_TARGET_ROT 0x30
#define MOUSELOOK_CAMERA_TARGET_ROT 0x40
#define UNITY_OBJECT_CACHED_PTR 0x10 // UnityEngine.Object.m_CachedPtr: 0 once destroyed
#define CURVED_CANVAS_RADIUS 0xA4    // HMUI.CurvedCanvasSettings._radius

#define MAX_ITEMS 512
#define AIM_FRAMES 8    // re-aim, and let the pointer hover, before pressing
#define PRESS_FRAMES 3
#define RELEASE_FRAMES 4

// --- IL2CPP lookups (resolved on the first command) ----------------------------------------

static bool g_init_done, g_init_ok;
static Il2CppClass *c_monobehaviour, *c_click, *c_down, *c_selectable, *c_interactable, *c_canvas,
    *c_canvas_group, *c_rect_transform, *c_camera, *c_tmp_text, *c_rect_mask, *c_mask, *c_curved, *c_toggle;
static Il2CppObject *t_monobehaviour, *t_canvas, *t_canvas_group, *t_camera, *t_tmp_text, *t_rect_mask, *t_mask, *t_curved;
static Il2CppObject *t_hover_hint; // optional: HMUI.HoverHint, labels for icon-only buttons
#define HOVER_HINT_TEXT 0x20       // HoverHint._text (string)
static const MethodInfo *m_find_objects, *m_name, *m_transform, *m_game_object, *m_get_component,
    *m_in_children, *m_in_parent, *m_one_in_parent, *m_active_enabled, *m_position, *m_parent,
    *m_transform_point, *m_inverse_dir, *m_rect, *m_world_to_screen, *m_pixel_w, *m_pixel_h, *m_alpha,
    *m_blocks, *m_ignore_parent, *m_group_interactable, *m_sel_interactable, *m_hmui_interactable,
    *m_text, *m_inverse_point, *m_layer, *m_culling_mask, *m_is_on, *m_camera_main, *m_set_position;

#define CORE "UnityEngine.CoreModule"

static bool ui_init(void)
{
    if (g_init_done)
        return g_init_ok;
    g_init_done = true;

    c_monobehaviour = bridge_find_class(CORE, "UnityEngine", "MonoBehaviour");
    c_click = bridge_find_class("UnityEngine.UI", "UnityEngine.EventSystems", "IPointerClickHandler");
    c_down = bridge_find_class("UnityEngine.UI", "UnityEngine.EventSystems", "IPointerDownHandler");
    c_selectable = bridge_find_class("UnityEngine.UI", "UnityEngine.UI", "Selectable");
    c_interactable = bridge_find_class(NULL, "HMUI", "Interactable");
    c_canvas = bridge_find_class(NULL, "UnityEngine", "Canvas");
    c_canvas_group = bridge_find_class(NULL, "UnityEngine", "CanvasGroup");
    c_rect_transform = bridge_find_class(CORE, "UnityEngine", "RectTransform");
    c_camera = bridge_find_class(CORE, "UnityEngine", "Camera");
    c_tmp_text = bridge_find_class("Unity.TextMeshPro", "TMPro", "TMP_Text");
    c_rect_mask = bridge_find_class("UnityEngine.UI", "UnityEngine.UI", "RectMask2D");
    c_mask = bridge_find_class("UnityEngine.UI", "UnityEngine.UI", "Mask");
    c_curved = bridge_find_class(NULL, "HMUI", "CurvedCanvasSettings");
    c_toggle = bridge_find_class("UnityEngine.UI", "UnityEngine.UI", "Toggle");
    m_set_position = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E74480); // set_position
    m_camera_main = bridge_find_method_rva(CORE, "UnityEngine", "Camera", 0x02DF8530); // get_main (static)
    m_is_on = bridge_find_method_rva("UnityEngine.UI", "UnityEngine.UI", "Toggle", 0x031BF2C0); // get_isOn
    t_curved = bridge_type_object(c_curved);
    Il2CppClass *c_hover_hint = bridge_find_class(NULL, "HMUI", "HoverHint");
    t_hover_hint = c_hover_hint ? bridge_type_object(c_hover_hint) : NULL;
    if (!t_hover_hint)
        LOG("ui: HMUI.HoverHint not found, icon-only buttons stay unlabelled");
    t_rect_mask = bridge_type_object(c_rect_mask);
    t_mask = bridge_type_object(c_mask);
    t_monobehaviour = bridge_type_object(c_monobehaviour);
    t_canvas = bridge_type_object(c_canvas);
    t_canvas_group = bridge_type_object(c_canvas_group);
    t_camera = bridge_type_object(c_camera);
    t_tmp_text = bridge_type_object(c_tmp_text);

    // By dump address: several of these have same-arity overloads or generic versions.
    m_find_objects = bridge_find_method_rva(CORE, "UnityEngine", "Object", 0x02E6B090);   // FindObjectsOfType(Type, bool)
    m_name = bridge_find_method_rva(CORE, "UnityEngine", "Object", 0x02E69820);           // get_name
    m_transform = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D490);   // get_transform
    m_game_object = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D4E0); // get_gameObject
    m_get_component = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D530); // GetComponent(Type)
    m_in_children = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5D9D0); // GetComponentsInChildren(Type, bool)
    m_in_parent = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5DCD0);   // GetComponentsInParent(Type, bool)
    m_one_in_parent = bridge_find_method_rva(CORE, "UnityEngine", "Component", 0x02E5DBC0); // GetComponentInParent(Type, bool)
    m_active_enabled = bridge_find_method_rva(CORE, "UnityEngine", "Behaviour", 0x02E5C3B0); // get_isActiveAndEnabled
    m_position = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E74380);    // get_position
    m_parent = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E75E30);      // get_parent
    m_transform_point = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E79460); // TransformPoint(Vector3)
    m_inverse_dir = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E78890); // InverseTransformDirection(Vector3)
    m_layer = bridge_find_method_rva(CORE, "UnityEngine", "GameObject", 0x02E63B00);     // get_layer
    m_culling_mask = bridge_find_method_rva(CORE, "UnityEngine", "Camera", 0x02DF3E60);   // get_cullingMask
    m_inverse_point = bridge_find_method_rva(CORE, "UnityEngine", "Transform", 0x02E79850); // InverseTransformPoint(Vector3)
    m_rect = bridge_find_method_rva(CORE, "UnityEngine", "RectTransform", 0x02E71750);    // get_rect
    m_world_to_screen = bridge_find_method_rva(CORE, "UnityEngine", "Camera", 0x02DF7340); // WorldToScreenPoint(Vector3)
    m_pixel_w = bridge_find_method_rva(CORE, "UnityEngine", "Camera", 0x02DF5E50);
    m_pixel_h = bridge_find_method_rva(CORE, "UnityEngine", "Camera", 0x02DF5EA0);
    m_alpha = bridge_find_method_rva(NULL, "UnityEngine", "CanvasGroup", 0x03172F00);
    m_blocks = bridge_find_method_rva(NULL, "UnityEngine", "CanvasGroup", 0x03173060);
    m_ignore_parent = bridge_find_method_rva(NULL, "UnityEngine", "CanvasGroup", 0x03173110);
    m_group_interactable = bridge_find_method_rva(NULL, "UnityEngine", "CanvasGroup", 0x03172FB0);
    m_sel_interactable = bridge_find_method_rva("UnityEngine.UI", "UnityEngine.UI", "Selectable", 0x031B2FA0); // IsInteractable()
    m_hmui_interactable = bridge_find_method_rva(NULL, "HMUI", "Interactable", 0x01AF9BF0); // get_interactable
    m_text = bridge_find_method_rva("Unity.TextMeshPro", "TMPro", "TMP_Text", 0x02D35A60);   // get_text

    const void *all[] = {c_monobehaviour, c_click, c_down, c_selectable, c_interactable, c_canvas,
                         c_canvas_group, c_rect_transform, c_camera, c_tmp_text, t_monobehaviour, t_canvas,
                         t_canvas_group, t_camera, t_tmp_text, m_find_objects, m_name, m_transform,
                         m_game_object, m_get_component, m_in_children, m_in_parent, m_one_in_parent,
                         m_active_enabled, m_position, m_parent, m_transform_point, m_inverse_dir, m_rect,
                         m_world_to_screen, m_pixel_w, m_pixel_h, m_alpha, m_blocks, m_ignore_parent,
                         m_group_interactable, m_sel_interactable, m_hmui_interactable, m_text,
                         c_rect_mask, c_mask, t_rect_mask, t_mask, m_inverse_point, m_layer, m_culling_mask, c_curved, t_curved, c_toggle, m_is_on, m_camera_main, m_set_position};
    g_init_ok = true;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        if (!all[i]) {
            LOG("ui: lookup %u failed", (unsigned)i);
            g_init_ok = false;
        }
    LOG("ui: IL2CPP lookups %s", g_init_ok ? "ok" : "FAILED");
    return g_init_ok;
}

// --- Thin wrappers over managed calls (instance: this, args..., MethodInfo*) ---------------

#define FN(m) ((m)->methodPointer)

static bool alive(void *obj) { return obj && *(void **)((uint8_t *)obj + UNITY_OBJECT_CACHED_PTR) != NULL; }

static Il2CppArray *find_objects(Il2CppObject *type)
{
    return ((Il2CppArray * (*)(void *, bool, const MethodInfo *)) FN(m_find_objects))(type, false, m_find_objects);
}
static void *obj0(const MethodInfo *m, void *self) { return ((void *(*)(void *, const MethodInfo *))FN(m))(self, m); }
static bool bool0(const MethodInfo *m, void *self) { return ((bool (*)(void *, const MethodInfo *))FN(m))(self, m); }
static float float0(const MethodInfo *m, void *self) { return ((float (*)(void *, const MethodInfo *))FN(m))(self, m); }
static int int0(const MethodInfo *m, void *self) { return ((int (*)(void *, const MethodInfo *))FN(m))(self, m); }
static Vec3 vec0(const MethodInfo *m, void *self) { return ((Vec3(*)(void *, const MethodInfo *))FN(m))(self, m); }
static Vec3 vec1(const MethodInfo *m, void *self, Vec3 v)
{
    return ((Vec3(*)(void *, Vec3, const MethodInfo *))FN(m))(self, v, m);
}
static void *components(const MethodInfo *m, void *self, Il2CppObject *type)
{
    return ((void *(*)(void *, Il2CppObject *, bool, const MethodInfo *))FN(m))(self, type, false, m);
}
static void *get_component(void *self, Il2CppObject *type)
{
    return ((void *(*)(void *, Il2CppObject *, const MethodInfo *))FN(m_get_component))(self, type, m_get_component);
}

// --- Output -----------------------------------------------------------------------------------

static void out_add(UiOut *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out_add(UiOut *o, const char *fmt, ...)
{
    if (o->len >= o->cap)
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(o->buf + o->len, o->cap - o->len, fmt, ap);
    va_end(ap);
    if (n > 0)
        o->len += (size_t)n < o->cap - o->len ? (size_t)n : o->cap - o->len - 1;
}

// UTF-16 managed string -> UTF-8, with TextMeshPro rich-text tags (<...>) removed and
// whitespace runs collapsed to one space.
static size_t managed_utf8(Il2CppString *s, char *out, size_t cap)
{
    size_t n = 0;
    if (!s || cap == 0)
        return 0;
    const uint16_t *c = il2cpp.string_chars(s);
    int32_t len = il2cpp.string_length(s);
    bool in_tag = false, space = true;
    for (int32_t i = 0; i < len; i++) {
        uint32_t ch = c[i];
        if (ch >= 0xD800 && ch < 0xDC00 && i + 1 < len) // surrogate pair
            ch = 0x10000 + ((ch - 0xD800) << 10) + (c[++i] - 0xDC00);
        if (ch == '<') { in_tag = true; continue; }
        if (in_tag) { if (ch == '>') in_tag = false; continue; }
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
            if (space)
                continue;
            ch = ' ';
            space = true;
        } else {
            space = false;
        }
        char tmp[4];
        size_t k;
        if (ch < 0x80) { tmp[0] = (char)ch; k = 1; }
        else if (ch < 0x800) { tmp[0] = (char)(0xC0 | ch >> 6); tmp[1] = (char)(0x80 | (ch & 0x3F)); k = 2; }
        else if (ch < 0x10000) { tmp[0] = (char)(0xE0 | ch >> 12); tmp[1] = (char)(0x80 | (ch >> 6 & 0x3F)); tmp[2] = (char)(0x80 | (ch & 0x3F)); k = 3; }
        else { tmp[0] = (char)(0xF0 | ch >> 18); tmp[1] = (char)(0x80 | (ch >> 12 & 0x3F)); tmp[2] = (char)(0x80 | (ch >> 6 & 0x3F)); tmp[3] = (char)(0x80 | (ch & 0x3F)); k = 4; }
        if (n + k >= cap)
            break;
        memcpy(out + n, tmp, k);
        n += k;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
    return n;
}

static void out_json_str(UiOut *o, const char *s);

// {"ok":false,"error":"..."} with the message JSON-escaped (it may quote user input).
static void out_error(UiOut *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void out_json_str(UiOut *o, const char *s)
{
    out_add(o, "\"");
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') out_add(o, "\\%c", ch);
        else if (ch < 0x20) out_add(o, "\\u%04x", ch);
        else out_add(o, "%c", ch);
    }
    out_add(o, "\"");
}

static void out_error(UiOut *o, const char *fmt, ...)
{
    char msg[768];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    out_add(o, "{\"ok\":false,\"error\":");
    out_json_str(o, msg);
    out_add(o, "}");
}

// --- Listing ----------------------------------------------------------------------------------

typedef struct {
    uint32_t handle;    // gchandle to the clickable component (kept until the next listing)
    void *game_object;  // for merging several handlers on one GameObject
    char types[96];
    char name[64];
    char path[160];
    char label[160];
    bool interactable;
    float alpha;
    Vec3 world;
    float sx, sy;       // screen pixels, origin top-left
    bool in_front, on_screen;
    int layer;
    int toggle_on; // -1: not a toggle, else Toggle.isOn
    uint32_t toggle_handle; // the Toggle, when it isn't the component in `handle` (else 0)
} Item;

static Item g_items[MAX_ITEMS];
static int g_count;

static void free_items(void)
{
    for (int i = 0; i < g_count; i++) {
        il2cpp.gchandle_free(g_items[i].handle);
        if (g_items[i].toggle_handle)
            il2cpp.gchandle_free(g_items[i].toggle_handle);
    }
    g_count = 0;
}

static void object_name(void *obj, char *out, size_t cap)
{
    out[0] = 0;
    if (alive(obj))
        managed_utf8((Il2CppString *)obj0(m_name, obj), out, cap);
}

// World position of a component's centre: the RectTransform's rect centre, else the pivot.
static Vec3 world_centre(void *component)
{
    void *tr = obj0(m_transform, component);
    if (il2cpp.class_is_assignable_from(c_rect_transform, bridge_object_class(tr))) {
        Rect r = ((Rect(*)(void *, const MethodInfo *))FN(m_rect))(tr, m_rect);
        Vec3 local = {r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f};
        return vec1(m_transform_point, tr, local);
    }
    return vec0(m_position, tr);
}

// Where the flat canvas point `flat` is actually drawn (and hit by the pointer):
// CurvedCanvasSettings.TransformPointFromCanvasTo3D, in the curved canvas's local space.
static Vec3 curved(void *component, Vec3 flat)
{
    void *cs = ((void *(*)(void *, Il2CppObject *, bool, const MethodInfo *))FN(m_one_in_parent))(
        component, t_curved, false, m_one_in_parent);
    if (!cs || !alive(cs))
        return flat;
    float radius = *(float *)((uint8_t *)cs + CURVED_CANVAS_RADIUS);
    if (fabsf(radius) < 0.1f)
        return flat;
    void *tr = obj0(m_transform, cs);
    Vec3 p = vec1(m_inverse_point, tr, flat);
    Vec3 q = {sinf(p.x / radius) * radius, p.y, cosf(p.x / radius) * radius - radius + p.z};
    return vec1(m_transform_point, tr, q);
}

// Effective CanvasGroup state above `component` (Unity's own rules: disabled groups don't count,
// ignoreParentGroups stops the walk). Returns false if a disabled Canvas hides it.
static bool canvas_state(void *component, float *alpha, bool *interactable)
{
    *alpha = 1.0f;
    *interactable = true;
    void *canvas = ((void *(*)(void *, Il2CppObject *, bool, const MethodInfo *))FN(m_one_in_parent))(
        component, t_canvas, false, m_one_in_parent);
    if (canvas && (!alive(canvas) || !bool0(m_active_enabled, canvas)))
        return false;
    Il2CppArray *groups = components(m_in_parent, component, t_canvas_group);
    uintptr_t n = groups ? il2cpp.array_length(groups) : 0;
    for (uintptr_t i = 0; i < n; i++) {
        void *g = bridge_array_data(groups)[i];
        if (!alive(g) || !bool0(m_active_enabled, g))
            continue;
        *alpha *= float0(m_alpha, g);
        if (!bool0(m_blocks, g) || !bool0(m_group_interactable, g))
            *interactable = false;
        if (bool0(m_ignore_parent, g))
            break;
    }
    return true;
}

// True if an enabled RectMask2D or Mask above `component` clips away the point `world`.
static bool clipped(void *component, Vec3 world)
{
    Il2CppObject *types[2] = {t_rect_mask, t_mask};
    for (int t = 0; t < 2; t++) {
        Il2CppArray *masks = components(m_in_parent, component, types[t]);
        uintptr_t n = masks ? il2cpp.array_length(masks) : 0;
        for (uintptr_t i = 0; i < n; i++) {
            void *m = bridge_array_data(masks)[i];
            if (!alive(m) || !bool0(m_active_enabled, m))
                continue;
            void *tr = obj0(m_transform, m);
            if (!il2cpp.class_is_assignable_from(c_rect_transform, bridge_object_class(tr)))
                continue;
            Vec3 p = vec1(m_inverse_point, tr, world);
            Rect r = ((Rect(*)(void *, const MethodInfo *))FN(m_rect))(tr, m_rect);
            if (p.x < r.x || p.x > r.x + r.w || p.y < r.y || p.y > r.y + r.h)
                return true;
        }
    }
    return false;
}

static void label_of(void *component, char *out, size_t cap)
{
    out[0] = 0;
    Il2CppArray *texts = components(m_in_children, component, t_tmp_text);
    uintptr_t n = texts ? il2cpp.array_length(texts) : 0;
    size_t len = 0;
    for (uintptr_t i = 0; i < n && len + 4 < cap; i++) {
        void *t = bridge_array_data(texts)[i];
        if (!alive(t))
            continue;
        char buf[128];
        if (!managed_utf8((Il2CppString *)obj0(m_text, t), buf, sizeof(buf)))
            continue;
        len += (size_t)snprintf(out + len, cap - len, "%s%s", len ? " | " : "", buf);
        if (len >= cap)
            len = cap - 1;
    }
    if (len || !t_hover_hint)
        return;
    // No text: icon-only buttons (e.g. the Solo level categories) carry their name as a hover hint.
    Il2CppArray *hints = components(m_in_children, component, t_hover_hint);
    n = hints ? il2cpp.array_length(hints) : 0;
    for (uintptr_t i = 0; i < n; i++) {
        void *h = bridge_array_data(hints)[i];
        if (alive(h) && managed_utf8(*(Il2CppString **)((uint8_t *)h + HOVER_HINT_TEXT), out, cap))
            return;
    }
}

static void path_of(void *component, char *out, size_t cap)
{
    // Up to three parents: "Grandparent/Parent/Self" helps tell same-named buttons apart.
    const char *parts[4];
    char names[4][48];
    int k = 0;
    for (void *tr = obj0(m_transform, component); tr && alive(tr) && k < 4; tr = obj0(m_parent, tr)) {
        object_name(tr, names[k], sizeof(names[k]));
        parts[k] = names[k];
        k++;
    }
    out[0] = 0;
    size_t len = 0;
    for (int i = k - 1; i >= 0 && len < cap; i--)
        len += (size_t)snprintf(out + len, cap - len, "%s%s", len ? "/" : "", parts[i]);
}

static bool is_clickable(Il2CppClass *k)
{
    if (!k || k == c_selectable)
        return false;
    if (il2cpp.class_is_assignable_from(c_click, k))
        return true;
    return il2cpp.class_is_assignable_from(c_down, k) &&
           (il2cpp.class_is_assignable_from(c_selectable, k) || il2cpp.class_is_assignable_from(c_interactable, k));
}

// The FPFC camera while its look control runs, else Camera.main (gameplay).
static void *camera_of(const UiFrame *f)
{
    void *cam = f->camera ? get_component(f->camera, t_camera) : NULL;
    if (!cam || !alive(cam))
        cam = ((void *(*)(const MethodInfo *))FN(m_camera_main))(m_camera_main);
    return cam && alive(cam) ? cam : NULL;
}

static void project(void *cam, Item *it)
{
    Vec3 s = vec1(m_world_to_screen, cam, it->world);
    int w = int0(m_pixel_w, cam), h = int0(m_pixel_h, cam);
    it->sx = s.x;
    it->sy = (float)h - s.y;
    it->in_front = s.z > 0.0f;
    it->on_screen = it->in_front && s.x >= 0 && s.x < w && it->sy >= 0 && it->sy < h;
}

static int item_cmp(const void *a, const void *b)
{
    const Item *x = a, *y = b;
    if (x->on_screen != y->on_screen)
        return x->on_screen ? -1 : 1;
    if (fabsf(x->sy - y->sy) > 8.0f)
        return x->sy < y->sy ? -1 : 1;
    return x->sx < y->sx ? -1 : x->sx > y->sx;
}

static void list_items(void *cam)
{
    free_items();
    Il2CppArray *objs = find_objects(t_monobehaviour);
    uintptr_t n = objs ? il2cpp.array_length(objs) : 0;
    for (uintptr_t i = 0; i < n; i++) {
        void *comp = bridge_array_data(objs)[i];
        Il2CppClass *k = bridge_object_class(comp);
        if (!alive(comp) || !is_clickable(k) || !bool0(m_active_enabled, comp))
            continue;
        void *go = obj0(m_game_object, comp);
        const char *kname = il2cpp.class_get_name(k);
        Item *dup = NULL;
        for (int j = 0; j < g_count; j++)
            if (g_items[j].game_object == go)
                dup = &g_items[j];
        if (dup) {
            size_t l = strlen(dup->types);
            snprintf(dup->types + l, sizeof(dup->types) - l, ",%s", kname);
            if (il2cpp.class_is_assignable_from(c_toggle, k)) {
                dup->toggle_on = bool0(m_is_on, comp);
                dup->toggle_handle = il2cpp.gchandle_new((Il2CppObject *)comp, false);
            }
            continue;
        }
        float alpha;
        bool group_ok;
        if (!canvas_state(comp, &alpha, &group_ok) || alpha <= 0.001f)
            continue;
        Vec3 world = world_centre(comp);
        if (clipped(comp, world))
            continue;
        if (g_count >= MAX_ITEMS)
            break;
        Item *it = &g_items[g_count];
        memset(it, 0, sizeof(*it));
        it->game_object = go;
        snprintf(it->types, sizeof(it->types), "%s", kname);
        object_name(go, it->name, sizeof(it->name));
        path_of(comp, it->path, sizeof(it->path));
        label_of(comp, it->label, sizeof(it->label));
        it->alpha = alpha;
        bool own = true;
        if (il2cpp.class_is_assignable_from(c_selectable, k))
            own = bool0(m_sel_interactable, comp);
        else if (il2cpp.class_is_assignable_from(c_interactable, k))
            own = bool0(m_hmui_interactable, comp);
        it->interactable = own && group_ok;
        it->world = curved(comp, world);
        it->toggle_on = il2cpp.class_is_assignable_from(c_toggle, k) ? bool0(m_is_on, comp) : -1;
        it->layer = int0(m_layer, go);
        if (cam)
            project(cam, it);
        it->handle = il2cpp.gchandle_new((Il2CppObject *)comp, false);
        g_count++;
    }
    // Sort for reading (on screen first, top to bottom, left to right), keeping handles with items.
    qsort(g_items, (size_t)g_count, sizeof(Item), item_cmp);
}

static void out_item(UiOut *o, int id, const Item *it)
{
    char toggle[24] = "";
    if (it->toggle_on >= 0)
        snprintf(toggle, sizeof(toggle), ",\"on\":%s", it->toggle_on ? "true" : "false");
    out_add(o, "{\"id\":%d,\"label\":", id);
    out_json_str(o, it->label);
    out_add(o, ",\"name\":");
    out_json_str(o, it->name);
    out_add(o, ",\"type\":");
    out_json_str(o, it->types);
    out_add(o, ",\"path\":");
    out_json_str(o, it->path);
    out_add(o, ",\"interactable\":%s,\"alpha\":%.2f,\"on_screen\":%s,\"screen\":[%.0f,%.0f],\"layer\":%d,\"world\":[%.2f,%.2f,%.2f]%s}",
            it->interactable ? "true" : "false", it->alpha, it->on_screen ? "true" : "false", it->sx, it->sy, it->layer, it->world.x, it->world.y, it->world.z, toggle);
}

// --- Clicking ---------------------------------------------------------------------------------

static struct {
    bool active;
    int id;
    int frame;
    int missed; // frames in a row without the FPFC camera control
    bool pressed;
} g_click;

// A click survives this many frames in a row without the camera control (a long frame while a
// list reloads, or the control pausing briefly) before it gives up.
#define CLICK_MAX_MISSED 30

static Quat axis_quat(float ax, float ay, float angle)
{
    Quat q = {ax * sinf(angle * 0.5f), ay * sinf(angle * 0.5f), 0.0f, cosf(angle * 0.5f)};
    return q;
}

// Point the camera (and so the menu pointer) at `world` by setting MouseLook's target rotations:
// yaw on the character, in its parent's space, and pitch on the camera.
static void aim_at(const UiFrame *f, Vec3 world)
{
    Vec3 cam = vec0(m_position, f->camera);
    Vec3 d = {world.x - cam.x, world.y - cam.y, world.z - cam.z};
    void *parent = obj0(m_parent, f->character);
    if (parent && alive(parent))
        d = vec1(m_inverse_dir, parent, d);
    float yaw = atan2f(d.x, d.z);
    float pitch = -atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)); // Unity: +X rotation looks down
    *(Quat *)((uint8_t *)f->mouselook + MOUSELOOK_CHARACTER_TARGET_ROT) = axis_quat(0, 1, yaw);
    *(Quat *)((uint8_t *)f->mouselook + MOUSELOOK_CAMERA_TARGET_ROT) = axis_quat(1, 0, pitch);
}

bool ui_click_pressed(void) { return g_click.active && g_click.pressed; }

static void *item_target(int id)
{
    if (id < 0 || id >= g_count)
        return NULL;
    void *comp = il2cpp.gchandle_get_target(g_items[id].handle);
    return alive(comp) ? comp : NULL;
}

static bool lower_contains(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] && (hay[i] | 0x20) == (needle[i] | 0x20))
            i++;
        if (i == nl)
            return true;
    }
    return nl == 0;
}

static bool click_start(const char *arg, const UiFrame *f, UiOut *o)
{
    if (!f->mouselook) {
        out_add(o, "{\"ok\":false,\"error\":\"the FPFC camera control isn't running here (gameplay?), can't aim\"}");
        return false;
    }
    char *end;
    long id = strtol(arg, &end, 10);
    bool by_id = *arg && *end == 0;
    if (!by_id) {
        // By text: list afresh. An exact label or name match (case-insensitive) wins, among all
        // visible elements: the first interactable one (on-screen items sort first), or an error
        // if it can't be clicked right now, never a different element. Only with no exact match
        // at all, a partial match, and only if it is the only interactable one.
        list_items(camera_of(f));
        id = -1;
        int exact = -1;
        for (int i = 0; i < g_count && id < 0; i++) {
            const Item *it = &g_items[i];
            if (strcasecmp(it->label, arg) != 0 && strcasecmp(it->name, arg) != 0)
                continue;
            if (exact < 0)
                exact = i;
            if (it->interactable)
                id = i;
        }
        if (id < 0 && exact >= 0) {
            out_error(o, "element %d \"%s\" (%s) matches \"%s\" but isn't interactable right now", exact,
                      g_items[exact].label, g_items[exact].path, arg);
            return false;
        }
        if (id < 0) {
            int hits[8], nh = 0;
            for (int i = 0; i < g_count; i++) {
                const Item *it = &g_items[i];
                if (it->interactable && (lower_contains(it->label, arg) || lower_contains(it->name, arg))) {
                    if (nh < 8)
                        hits[nh] = i;
                    nh++;
                }
            }
            if (nh == 0) {
                out_error(o, "no visible interactable element matches \"%s\"", arg);
                return false;
            }
            if (nh > 1) {
                char list[512];
                size_t len = 0;
                for (int j = 0; j < nh && j < 8 && len < sizeof(list); j++)
                    len += (size_t)snprintf(list + len, sizeof(list) - len, "%s%d \"%s\"", j ? ", " : "",
                                            hits[j], g_items[hits[j]].label[0] ? g_items[hits[j]].label : g_items[hits[j]].name);
                out_error(o, "\"%s\" partly matches %d elements, use the full label or an id: %s%s", arg, nh, list,
                          nh > 8 ? ", ..." : "");
                return false;
            }
            id = hits[0];
        }
    }
    void *comp = item_target((int)id);
    if (!comp) {
        out_add(o, "{\"ok\":false,\"error\":\"no element %ld in the last listing (or it is gone); run ui again\"}", id);
        return false;
    }
    g_click.active = true;
    g_click.id = (int)id;
    g_click.frame = 0;
    g_click.missed = 0;
    g_click.pressed = false;
    LOG("ui: clicking %ld \"%s\" (%s)", id, g_items[id].label, g_items[id].path);
    return true;
}

static bool click_step(const UiFrame *f, UiOut *o)
{
    if (!f->mouselook) {
        // Hold the button state and wait; only give up if the control stays away.
        if (++g_click.missed <= CLICK_MAX_MISSED)
            return true;
        g_click.active = false;
        out_error(o, "the FPFC camera control stopped for %d frames during the click (%s)", CLICK_MAX_MISSED,
                  g_click.frame >= AIM_FRAMES ? "the press was sent" : "before the press");
        return false;
    }
    g_click.missed = 0;
    void *comp = item_target(g_click.id);
    if (!comp) {
        g_click.active = false;
        out_add(o, "{\"ok\":false,\"error\":\"element %d went away before the click\"}", g_click.id);
        return false;
    }
    int fr = g_click.frame++;
    if (fr < AIM_FRAMES + PRESS_FRAMES)
        aim_at(f, curved(comp, world_centre(comp))); // keep aiming while hovering and pressing
    g_click.pressed = fr >= AIM_FRAMES && fr < AIM_FRAMES + PRESS_FRAMES;
    if (fr < AIM_FRAMES + PRESS_FRAMES + RELEASE_FRAMES)
        return true;
    g_click.active = false;
    Item *it = &g_items[g_click.id];
    it->world = curved(comp, world_centre(comp));
    if (it->toggle_on >= 0) {
        void *t = it->toggle_handle ? il2cpp.gchandle_get_target(it->toggle_handle) : comp;
        if (alive(t))
            it->toggle_on = bool0(m_is_on, t);
    }
    void *cam = camera_of(f);
    if (cam)
        project(cam, it);
    out_add(o, "{\"ok\":true,\"clicked\":");
    out_item(o, g_click.id, it);
    out_add(o, "}");
    return false;
}

// --- Commands ---------------------------------------------------------------------------------

bool ui_start(const char *line, const UiFrame *f, UiOut *o)
{
    o->len = 0;
    o->buf[0] = 0;
    while (*line == ' ')
        line++;
    if (!ui_init()) {
        out_add(o, "{\"ok\":false,\"error\":\"IL2CPP lookups failed, see fpfc.log\"}");
        return false;
    }
    if (strcmp(line, "ui") == 0) {
        void *cam = camera_of(f);
        list_items(cam);
        char cam_name[64];
        object_name(cam, cam_name, sizeof(cam_name));
        out_add(o, "{\"ok\":true,\"camera\":");
        out_json_str(o, cam_name);
        Vec3 cp = cam ? vec0(m_position, obj0(m_transform, cam)) : (Vec3){0, 0, 0};
        out_add(o, ",\"camera_pos\":[%.2f,%.2f,%.2f]", cp.x, cp.y, cp.z);
        char cam_path[160] = "";
        if (cam)
            path_of(cam, cam_path, sizeof(cam_path));
        out_add(o, ",\"camera_path\":");
        out_json_str(o, cam_path);
        out_add(o, ",\"culling_mask\":\"0x%x\",\"count\":%d,\"items\":[", cam ? (unsigned)int0(m_culling_mask, cam) : 0u, g_count);
        for (int i = 0; i < g_count; i++) {
            if (i)
                out_add(o, ",");
            out_item(o, i, &g_items[i]);
        }
        out_add(o, "]}");
        if (o->len + 1 >= o->cap)
            LOG("ui: reply truncated at %u bytes", (unsigned)o->len);
        return false;
    }
    if (strncmp(line, "click ", 6) == 0) {
        const char *arg = line + 6;
        while (*arg == ' ')
            arg++;
        return click_start(arg, f, o);
    }
    if (strncmp(line, "camera ", 7) == 0) {
        Vec3 p;
        void *cam = camera_of(f);
        if (!cam || sscanf(line + 7, "%f %f %f", &p.x, &p.y, &p.z) != 3) {
            out_add(o, "{\"ok\":false,\"error\":\"camera <x> <y> <z> (world position)\"}");
            return false;
        }
        ((void (*)(void *, Vec3, const MethodInfo *))FN(m_set_position))(obj0(m_transform, cam), p, m_set_position);
        out_add(o, "{\"ok\":true}");
        return false;
    }
    if (strcmp(line, "menu") == 0) {
        input_inject_menu();
        out_add(o, "{\"ok\":true,\"pressed\":\"menu\"}");
        return false;
    }
    if (strncmp(line, "key ", 4) == 0) {
        const char *k = line + 4;
        while (*k == ' ')
            k++;
        int code = 0;
        if (k[0] && !k[1] && ((k[0] >= 'a' && k[0] <= 'z') || (k[0] >= '0' && k[0] <= '9')))
            code = k[0]; // KeyCode for letters and digits is their ASCII value
        else if (k[0] >= 'A' && k[0] <= 'Z' && !k[1])
            code = k[0] + 32;
        else if (strcasecmp(k, "escape") == 0)
            code = 27;
        else if (strcasecmp(k, "space") == 0)
            code = 32;
        else if (strcasecmp(k, "return") == 0 || strcasecmp(k, "enter") == 0)
            code = 13;
        if (!code) {
            out_add(o, "{\"ok\":false,\"error\":\"key: a letter, a digit, escape, space or return\"}");
            return false;
        }
        input_inject_key(code);
        out_add(o, "{\"ok\":true,\"pressed\":%d}", code);
        return false;
    }
    if (strcmp(line, "ping") == 0) {
        out_add(o, "{\"ok\":true}");
        return false;
    }
    out_add(o, "{\"ok\":false,\"error\":\"commands: ui | click <id> | click <text> | menu | key <k> | ping\"}");
    return false;
}

// In a level the FPFC look control doesn't run, and with no headset the gameplay camera
// (LocalPlayerGameCore/Origin/VRGameCore/MainCamera) sits at (-0.35, 1.35, 2.24): in front of
// the pause menu, which the game puts ~2 m ahead of the player's spot, so the menu was behind
// the camera. Put each new gameplay camera at the player's head, where the menu's FPFC camera
// starts and a VR player stands. Nothing resets it afterwards, so this is done once per camera.
#define PLAYER_HEAD_X 0.0f
#define PLAYER_HEAD_Y 1.7f
#define PLAYER_HEAD_Z 0.0f

void ui_place_level_camera(const UiFrame *f)
{
    static void *placed;
    static int skip;
    if (f->mouselook || ++skip < 15) // menus have their own control; check every 15 frames
        return;
    skip = 0;
    if (!ui_init())
        return;
    void *cam = ((void *(*)(const MethodInfo *))FN(m_camera_main))(m_camera_main);
    if (!cam || !alive(cam) || cam == placed)
        return;
    placed = cam;
    char name[64];
    object_name(cam, name, sizeof(name));
    if (strcmp(name, "MainCamera") != 0) // only the gameplay camera, never MenuMainCamera
        return;
    void *tr = obj0(m_transform, cam);
    Vec3 before = vec0(m_position, tr);
    Vec3 head = {PLAYER_HEAD_X, PLAYER_HEAD_Y, PLAYER_HEAD_Z};
    ((void (*)(void *, Vec3, const MethodInfo *))FN(m_set_position))(tr, head, m_set_position);
    LOG("level camera %s moved from (%.2f, %.2f, %.2f) to the player's head (%.2f, %.2f, %.2f)", name, before.x,
        before.y, before.z, head.x, head.y, head.z);
}

bool ui_step(const UiFrame *f, UiOut *o)
{
    if (g_click.active)
        return click_step(f, o);
    return false;
}
