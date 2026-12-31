/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/services/bas.h>

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <dt-bindings/zmk/modifiers.h>

#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>
#endif

#include "modifiers.h"

struct modifiers_state {
    uint8_t modifiers;
#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
    bool win_mode;
#endif
};

struct modifier_symbol {
    uint8_t modifier;
    const lv_img_dsc_t *symbol_dsc;
    lv_obj_t *symbol;
    lv_obj_t *selection_line;
    bool is_active;
};

LV_IMG_DECLARE(control_icon);
struct modifier_symbol ms_control = {
    .modifier = MOD_LCTL | MOD_RCTL,
    .symbol_dsc = &control_icon,
};

LV_IMG_DECLARE(shift_icon);
struct modifier_symbol ms_shift = {
    .modifier = MOD_LSFT | MOD_RSFT,
    .symbol_dsc = &shift_icon,
};

#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)

/*
 * Runtime Mac/Windows switching.
 *
 * Each of the four on-screen positions owns its LVGL image and underline.
 * Which modifier (mask + icon) a position shows depends on the mode:
 *   Mac:     control, option, command, shift
 *   Windows: win, alt, control, shift
 * The mode is Windows while the configured Windows layer (a layer ID, not a
 * display index) is active, otherwise Mac. Because WIN_BASE stays active under
 * the momentary Windows lower/raise layers and the numpad layer, those inherit
 * the Windows symbols.
 */

LV_IMG_DECLARE(opt_icon);
LV_IMG_DECLARE(cmd_icon);
LV_IMG_DECLARE(alt_icon);
LV_IMG_DECLARE(win_icon);

/* One entry per screen position, left to right. The objects are created once. */
static struct modifier_symbol positions[4] = {
    {.modifier = MOD_LCTL | MOD_RCTL, .symbol_dsc = &control_icon},
    {.modifier = MOD_LALT | MOD_RALT, .symbol_dsc = &opt_icon},
    {.modifier = MOD_LGUI | MOD_RGUI, .symbol_dsc = &cmd_icon},
    {.modifier = MOD_LSFT | MOD_RSFT, .symbol_dsc = &shift_icon},
};

struct position_content {
    uint8_t modifier;
    const lv_img_dsc_t *symbol_dsc;
};

static const struct position_content mac_layout[4] = {
    {MOD_LCTL | MOD_RCTL, &control_icon},
    {MOD_LALT | MOD_RALT, &opt_icon},
    {MOD_LGUI | MOD_RGUI, &cmd_icon},
    {MOD_LSFT | MOD_RSFT, &shift_icon},
};

static const struct position_content win_layout[4] = {
    {MOD_LGUI | MOD_RGUI, &win_icon},
    {MOD_LALT | MOD_RALT, &alt_icon},
    {MOD_LCTL | MOD_RCTL, &control_icon},
    {MOD_LSFT | MOD_RSFT, &shift_icon},
};

#define NUM_SYMBOLS 4

/* Mode currently drawn on screen. Only touched from the display work queue. */
static bool drawn_win_mode = false;
static bool drawn_valid = false;

static bool windows_layer_active(void) {
    return zmk_keymap_layer_active(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS_WIN_LAYER);
}

#elif IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_MAC_MODIFIERS)
LV_IMG_DECLARE(opt_icon);
struct modifier_symbol ms_opt = {
    .modifier = MOD_LALT | MOD_RALT,
    .symbol_dsc = &opt_icon,
};

LV_IMG_DECLARE(cmd_icon);
struct modifier_symbol ms_cmd = {
    .modifier = MOD_LGUI | MOD_RGUI,
    .symbol_dsc = &cmd_icon,
};

struct modifier_symbol *modifier_symbols[] = {
    // this order determines the order of the symbols
    &ms_control,
    &ms_opt,
    &ms_cmd,
    &ms_shift
};
#define NUM_SYMBOLS (sizeof(modifier_symbols) / sizeof(struct modifier_symbol *))
#else
LV_IMG_DECLARE(alt_icon);
struct modifier_symbol ms_alt = {
    .modifier = MOD_LALT | MOD_RALT,
    .symbol_dsc = &alt_icon,
};

LV_IMG_DECLARE(win_icon);
struct modifier_symbol ms_win = {
    .modifier = MOD_LGUI | MOD_RGUI,
    .symbol_dsc = &win_icon,
};

struct modifier_symbol *modifier_symbols[] = {
    // this order determines the order of the symbols
    &ms_win,
    &ms_alt,
    &ms_control,
    &ms_shift
};
#define NUM_SYMBOLS (sizeof(modifier_symbols) / sizeof(struct modifier_symbol *))
#endif

#if !IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
#define POS(i) (modifier_symbols[i])
#else
#define POS(i) (&positions[i])
#endif

static sys_slist_t widgets = SYS_SLIST_STATIC_INIT(&widgets);

static void anim_y_cb(void *var, int32_t v) {
    lv_obj_set_y(var, v);
}

static void move_object_y(void *obj, int32_t from, int32_t to) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_time(&a, 200); // will be replaced with lv_anim_set_duration
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_values(&a, from, to);
    lv_anim_start(&a);
}

#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
/* Put a position straight into its resting or active place, without animation. */
static void snap_position(struct modifier_symbol *p, bool active) {
    lv_anim_del(p->symbol, anim_y_cb);
    lv_anim_del(p->selection_line, anim_y_cb);
    lv_obj_set_y(p->symbol, active ? 0 : 1);
    lv_obj_set_y(p->selection_line, active ? SIZE_SYMBOLS + 2 : SIZE_SYMBOLS + 4);
    p->is_active = active;
}

/* Update which modifier each position stands for. With update_objects false
 * (before the LVGL objects exist) only the masks and icon pointers change. */
static void apply_mode_ex(bool win_mode, bool update_objects) {
    const struct position_content *layout = win_mode ? win_layout : mac_layout;

    for (int i = 0; i < NUM_SYMBOLS; i++) {
        positions[i].modifier = layout[i].modifier;
        positions[i].symbol_dsc = layout[i].symbol_dsc;
        if (update_objects) {
            lv_img_set_src(positions[i].symbol, layout[i].symbol_dsc);
        }
    }
    drawn_win_mode = win_mode;
    drawn_valid = true;
}
#endif

static void set_modifiers(lv_obj_t *widget, struct modifiers_state state) {
#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
    bool mode_changed = !drawn_valid || state.win_mode != drawn_win_mode;
    if (mode_changed) {
        apply_mode_ex(state.win_mode, true);
    }
#endif
    for (int i = 0; i < NUM_SYMBOLS; i++) {
        bool mod_is_active = state.modifiers & POS(i)->modifier;

#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
        if (mode_changed) {
            /* The icon in this position may now stand for a different modifier,
             * so place it directly instead of animating from the old meaning. */
            snap_position(POS(i), mod_is_active);
            continue;
        }
#endif
        if (mod_is_active && !POS(i)->is_active) {
            move_object_y(POS(i)->symbol, 1, 0);
            move_object_y(POS(i)->selection_line, SIZE_SYMBOLS + 4, SIZE_SYMBOLS + 2);
            POS(i)->is_active = true;
        } else if (!mod_is_active && POS(i)->is_active) {
            move_object_y(POS(i)->symbol, 0, 1);
            move_object_y(POS(i)->selection_line, SIZE_SYMBOLS + 2, SIZE_SYMBOLS + 4);
            POS(i)->is_active = false;
        }
    }
}

void modifiers_update_cb(struct modifiers_state state) {
    struct zmk_widget_modifiers *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_modifiers(widget->obj, state); }
}

static struct modifiers_state modifiers_get_state(const zmk_event_t *eh) {
    return (struct modifiers_state) {
        .modifiers = zmk_hid_get_explicit_mods(),
#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
        .win_mode = windows_layer_active(),
#endif
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_modifiers, struct modifiers_state,
                            modifiers_update_cb, modifiers_get_state)

ZMK_SUBSCRIPTION(widget_modifiers, zmk_keycode_state_changed);
#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
ZMK_SUBSCRIPTION(widget_modifiers, zmk_layer_state_changed);
#endif

int zmk_widget_modifiers_init(struct zmk_widget_modifiers *widget, lv_obj_t *parent) {
    widget->obj = lv_obj_create(parent);

    lv_obj_set_size(widget->obj, NUM_SYMBOLS * (SIZE_SYMBOLS + 1) + 1, SIZE_SYMBOLS + 3);

    static lv_style_t style_line;
    lv_style_init(&style_line);
    lv_style_set_line_width(&style_line, 2);

    static const lv_point_t selection_line_points[] = { {0, 0}, {SIZE_SYMBOLS, 0} };

#if IS_ENABLED(CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS)
    /* Draw the right set from the start, in case the Windows layer was already
     * active (e.g. restored) before the screen was created. */
    apply_mode_ex(windows_layer_active(), false);
#endif

    for (int i = 0; i < NUM_SYMBOLS; i++) {
        POS(i)->symbol = lv_img_create(widget->obj);
        lv_obj_align(POS(i)->symbol, LV_ALIGN_TOP_LEFT, 1 + (SIZE_SYMBOLS + 1) * i, 1);
        lv_img_set_src(POS(i)->symbol, POS(i)->symbol_dsc);

        POS(i)->selection_line = lv_line_create(widget->obj);
        lv_line_set_points(POS(i)->selection_line, selection_line_points, 2);
        lv_obj_add_style(POS(i)->selection_line, &style_line, 0);
        lv_obj_align_to(POS(i)->selection_line, POS(i)->symbol, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 3);
    }

    sys_slist_append(&widgets, &widget->node);

    widget_modifiers_init();

    return 0;
}

lv_obj_t *zmk_widget_modifiers_obj(struct zmk_widget_modifiers *widget) {
    return widget->obj;
}
