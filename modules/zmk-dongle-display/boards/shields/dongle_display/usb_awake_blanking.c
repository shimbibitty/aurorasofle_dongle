/*
 * USB-aware display blanking for the dongle display add-on.
 *
 * SPDX-License-Identifier: MIT
 *
 * Keeps the screen on and updating while USB power is present. On battery it
 * blanks after the usual idle timeout, like ZMK's own blank-on-idle.
 *
 * Used together with CONFIG_ZMK_DISPLAY_BLANK_ON_IDLE=n, which removes ZMK's
 * own idle blanking. ZMK's unblank_display_cb() and display_timer are not
 * static in ZMK v0.3, so they can be reused here; blanking is done the same
 * way ZMK's blank_display_cb() does it.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/activity.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/usb.h>
#include <zmk/events/usb_conn_state_changed.h>

/* Defined in ZMK's src/display/main.c (not static). */
extern void unblank_display_cb(struct k_work *work);
extern struct k_timer display_timer;

static const struct device *display = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

/* Only touched from the display work queue. */
static bool blanked = false;
static bool started = false;

static void usb_awake_apply(void) {
    if (!zmk_display_is_initialized() || !device_is_ready(display)) {
        return;
    }

    enum zmk_activity_state activity = zmk_activity_get_state();
    bool idle = (activity == ZMK_ACTIVITY_IDLE || activity == ZMK_ACTIVITY_SLEEP);
    bool usb_powered = zmk_usb_is_powered();
    bool want_blank = idle && !usb_powered;

    if (!started) {
        /* ZMK's initialize_display() leaves the screen unblanked with the tick
         * timer running, so start from that known state. */
        started = true;
        blanked = false;
    }

    if (want_blank == blanked) {
        return;
    }

    if (want_blank) {
        k_timer_stop(&display_timer);
        display_blanking_on(display);
    } else {
        unblank_display_cb(NULL);
    }
    blanked = want_blank;
    LOG_DBG("display %s (activity %d, usb %d)", want_blank ? "blanked" : "on", activity,
            usb_powered);
}

static void usb_awake_work_cb(struct k_work *work) { usb_awake_apply(); }

K_WORK_DEFINE(usb_awake_work, usb_awake_work_cb);

static int usb_awake_listener(const zmk_event_t *eh) {
    /* Do the display work on the display queue, like ZMK's own blanking. */
    k_work_submit_to_queue(zmk_display_work_q(), &usb_awake_work);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(dongle_display_usb_awake, usb_awake_listener);
ZMK_SUBSCRIPTION(dongle_display_usb_awake, zmk_activity_state_changed);
ZMK_SUBSCRIPTION(dongle_display_usb_awake, zmk_usb_conn_state_changed);

/* Called from the status screen creation, which runs inside
 * initialize_display() on the display work queue, before it unblanks. Queue
 * one evaluation so the boot state is applied right after init finishes. */
void dongle_display_usb_awake_init(void) {
    k_work_submit_to_queue(zmk_display_work_q(), &usb_awake_work);
}
