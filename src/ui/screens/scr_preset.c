/*
 * 01 Preset (home, tab PRESET), top to bottom as the pedal is laid out: the chain as a strip of tiles (with
 * parallel lanes: the PRE blocks, lanes A and B stacked between two marks, the POST blocks; rows with ends of their
 * own: a line of tiles per row), the preset's number and name with its amp / cab, what footswitches A-D do as four
 * pills over them (the bank's four presets, the one playing in amber), and the three quick knobs in the dock.
 *
 * Controls: MENU turns = previous / next preset, MENU press or EFX = chain tab (the stomp and scene tabs share
 * this), knobs 1-3 = quick knobs, CTRL = the controls map (footswitches, pedals, MIDI, quick knobs; the stomp and
 * scene tabs too).
 * Touch: tap a tile = edit that block, hold it = on/off (a bar fills along its bottom); swipe the preset name left /
 * right = next / previous preset, up / down = bank, tap it = the presets list; a pill is its footswitch: tap = step
 * on it; drag a quick knob = turn it, hold it = what it turns (the assignments).
 */
#include "fw/presets.h"
#include "ui/footswitch.h"
#include "ui/i18n.h"
#include "ui/theme.h"
#include "ui/ui_internal.h"
#include "ui/widgets/dock.h"
#include "ui/widgets/fs_keys.h"
#include "ui/widgets/strip.h"
#include "ui/widgets/top_bar.h"
#include "platform/sdram.h"
#include "ui/sdram_code.h"           /* last: this screen runs from SDRAM */

#define STRIP_Y    (UI_TOPBAR_H + 5)
#define TILE_H     26               /* the strip's height with one row (ui/widgets/strip.c) */
#define AVAIL      (UI_W - 2 * UI_GUTTER)
#define PILL_H     30
#define PILL_Y     (UI_H - UI_DOCK_H - UI_GAP - PILL_H)
#define PILL_PAD   9
#define PILL_NAME  (PILL_PAD + 17)  /* a pill's text, after its letter */
#define HERO_X     (UI_GUTTER + 2)
#define KEYS       4                /* A-D */

struct pill {
    lv_obj_t *box, *key, *name;
};

static struct {
    lv_obj_t *mid;
    struct strip strip;
    lv_obj_t *number, *name, *subtitle;
    struct pill pills[KEYS];
    struct dock dock;
} s SDRAM_BSS;

static void on_title(struct ui_ctx *ui, const struct gesture *g)
{
    if (g->kind == GESTURE_TAP) {                   /* the presets list */
        ui_go(SCR_PRESETS);
        return;
    }
    int d = gesture_swipe_x(g);
    if (d) {
        ui_load_preset(ui->rig->index - d);         /* finger to the left = next */
        return;
    }
    d = gesture_swipe_y(g);
    if (d)
        ui_press(d < 0 ? BTN_BANK_UP : BTN_BANK_DOWN);
}

/* a pill is its footswitch (tag = the key): tap = step on it; a swipe that starts on it is the name's */
static void on_pill(struct ui_ctx *ui, const struct gesture *g)
{
    if (g->kind == GESTURE_TAP) {
        footswitch_press(ui, g->tag);
        ui_changed();
    } else {
        on_title(ui, g);
    }
}

/* drag = turn it, hold = what it turns (the assignments, on its row) */
static void on_knob(struct ui_ctx *ui, const struct gesture *g)
{
    if (g->kind == GESTURE_LONG) {
        ui->assign_row = g->tag;
        ui_go(SCR_ASSIGN);
        return;
    }
    const struct quick_knob *q = &ui->assign.quick[g->tag];
    if (q->slot == QUICK_VOLUME)
        ui_volume_drag(ui, g);
    else if (q->slot == QUICK_BPM)
        ui_bpm_drag(ui, g);
    else
        ui_param_drag(ui, q->slot, q->k, g);
}

static void create(struct ui_ctx *ui, lv_obj_t *root)
{
    (void)ui;
    static const char *const keys[KEYS] = { "A", "B", "C", "D" };
    s.mid = theme_box(root, 0, STRIP_Y + TILE_H, UI_W, PILL_Y - STRIP_Y - TILE_H, C_BG);
    gesture_bind(s.mid, on_title, 0);
    strip_create(&s.strip, root, STRIP_Y, TILE_H);

    s.number = theme_label(root, &font_hero_76, C_ACCENT, -1);
    s.name = theme_label(root, &font_title_40, C_PRIMARY, 0);
    theme_one_line(s.name, 100);
    s.subtitle = theme_label(root, &font_label_14, C_SECOND, 0);
    theme_one_line(s.subtitle, 100);

    for (int k = 0; k < KEYS; k++) {
        struct pill *p = &s.pills[k];
        int x = UI_GUTTER + k * (AVAIL + UI_GAP) / KEYS;
        int w = UI_GUTTER + (k + 1) * (AVAIL + UI_GAP) / KEYS - UI_GAP - x;
        p->box = theme_box(root, x, PILL_Y, w, PILL_H, C_SURFACE);
        lv_obj_set_style_radius(p->box, R_CARD, 0);
        gesture_bind(p->box, on_pill, k);
        p->key = theme_label(p->box, &font_body_16, C_SECOND, 0);
        lv_label_set_text_static(p->key, keys[k]);
        lv_obj_align(p->key, LV_ALIGN_LEFT_MID, PILL_PAD, 0);
        p->name = theme_label(p->box, &font_label_14, C_SECOND, 0);
        theme_one_line(p->name, w - PILL_NAME - PILL_PAD);
        lv_obj_align(p->name, LV_ALIGN_LEFT_MID, PILL_NAME, 0);
    }
    dock_create(&s.dock, root);
    for (int i = 0; i < QUICK_COUNT; i++)
        gesture_bind_hold(s.dock.cell[i].box, on_knob, i, s.dock.cell[i].hold);
}

/* what A-D do in this mode, as the footswitches would: the bank's presets (the factory's, and most presets'), else
   what the key does in the stomp cards' words */
static void refresh_pills(struct ui_ctx *ui)
{
    const struct rig *r = ui->rig;
    int bank = r->index / KEYS, mode = footswitch_mode_bit(ui);
    for (int k = 0; k < KEYS; k++) {
        struct pill *p = &s.pills[k];
        const struct control *l = control_first(r, k, mode, 0, CA_NONE);
        char text[48], stored[PRESET_NAME_LEN + 1];
        int lit = 0, quiet = 0;
        if (l && l->action == CA_FN && l->arg >= FSF_PRESET_A && l->arg <= FSF_PRESET_D) {
            int n = l->arg - FSF_PRESET_A;
            lit = bank * KEYS + n == r->index;
            /* the playing one as edited, the others as stored: read every time (a table look-up), the Studio may
               have stored or moved one of them meanwhile */
            presets_name(&r->src, bank * KEYS + n, stored);
            const char *name = lit ? r->preset.name : stored;
            quiet = !name[0];
            lv_snprintf(text, sizeof text, "%s", name[0] ? name : T(MSG_SCREENS_EMPTY));
        } else if (!l || l->action == CA_NOTHING) {
            quiet = 1;
            lv_snprintf(text, sizeof text, "%s", T(MSG_PRESET_NOTHING));
        } else {                                    /* as the stomp card names it: its own name, else its links */
            const char *own = control_table(r, k, mode, 0)->label[k];
            fs_key_text(ui, k, mode, 0, text, sizeof text);
            if (own[0] && !control_alt(r, k, mode))
                lv_snprintf(text, sizeof text, "%s", own);
            lit = control_state(r, k, mode, 0) == 1;
        }
        theme_set_bg(p->box, lit ? C_ACCENT_BG : C_SURFACE);
        theme_set_color(p->key, lit ? C_ACCENT : C_SECOND);
        theme_set_text(p->name, text);
        theme_set_color(p->name, lit ? C_PRIMARY : quiet ? C_QUIET : C_SECOND);
    }
}

static void refresh_knobs(struct ui_ctx *ui)
{
    for (int i = 0; i < QUICK_COUNT; i++) {
        const struct quick_knob *q = &ui->assign.quick[i];
        char value[24];
        if (q->slot == QUICK_VOLUME) {
            lv_snprintf(value, sizeof value, "%d", ui->rig->preset.volume);
            dock_set(&s.dock, i, T(MSG_PRESET_VOLUME), "", value, ui->rig->preset.volume / 100.0f, C_ACCENT, 0);
            continue;
        }
        if (q->slot == QUICK_BPM) {                 /* the global tempo: the preset's is not what plays */
            int bpm = ui->rig->preset.bpm, global = ui->rig->global_bpm != 0;
            lv_snprintf(value, sizeof value, "%d", bpm);
            dock_set(&s.dock, i, "BPM", global ? T(MSG_PRESET_GLOBAL) : "", value, (bpm - 40) / 260.0f, C_ACCENT,
                     global);
            continue;
        }
        struct rig_param p;
        if (q->slot < 0 || rig_param(ui->rig, q->slot, q->k, &p) != 0) {
            dock_set(&s.dock, i, "", "", "\xE2\x80\x93", -1, C_ACCENT, 1);
            continue;
        }
        dock_set(&s.dock, i, p.def.name, ui_slot_tag(ui, q->slot), p.text, ui_param_frac(&p),
                 theme_menu_color(ui->rig->preset.slot[q->slot].menu), 0);
    }
}

/* turning a quick knob when the knobs are not on screen (the stomp and scene tabs do not draw them):
 * a toast shows what the knob changed and its new value, the number moving as it turns. */
static void quick_knob_toast(struct ui_ctx *ui, int i)
{
    const struct quick_knob *q = &ui->assign.quick[i];
    char msg[48];
    if (q->slot == QUICK_VOLUME) {
        lv_snprintf(msg, sizeof msg, "PRESET VOL  %d", ui->rig->preset.volume);
    } else if (q->slot == QUICK_BPM) {
        lv_snprintf(msg, sizeof msg, "BPM  %d", ui->rig->preset.bpm);
    } else {
        struct rig_param p;
        if (q->slot < 0 || rig_param(ui->rig, q->slot, q->k, &p) != 0)
            return;                                 /* nothing assigned: no toast */
        char label[24];
        ui_param_label(&p, label, sizeof label);
        const char *tag = ui_slot_tag(ui, q->slot);
        if (tag && tag[0])
            lv_snprintf(msg, sizeof msg, "%s %s  %s", tag, label, p.text);
        else
            lv_snprintf(msg, sizeof msg, "%s  %s", label, p.text);
    }
    ui_toast(msg);
}

static void refresh(struct ui_ctx *ui)
{
    const struct rig *r = ui->rig;
    char label[8], sub[64];
    top_bar_tabs(SCR_PRESET);
    int strip = strip_refresh(&s.strip, ui, 0);
    lv_obj_set_height(s.strip.row, strip);
    /* the number and the name take what the strip leaves above the pills */
    int y0 = STRIP_Y + strip + UI_GAP, hh = PILL_Y - UI_GAP - y0;
    lv_obj_set_y(s.mid, y0);
    lv_obj_set_height(s.mid, hh);

    preset_label(r->index, label);
    theme_set_text(s.number, label);
    theme_set_text(s.name, r->preset.name[0] ? r->preset.name : T(MSG_SCREENS_EMPTY));
    theme_set_color(s.name, r->preset.name[0] ? C_PRIMARY : C_QUIET);
    /* subtitle: the amp and cab of the preset, like "Brit 800 · 4x12 V30" */
    sub[0] = 0;
    int amp = -1, cab = -1;
    for (int pos = 0; pos < r->preset.count; pos++) {
        int slot = r->preset.order[pos], m = r->preset.slot[slot].menu;
        if (amp < 0 && (m == MENU_AMP || m == MENU_CLONE))
            amp = slot;
        if (cab < 0 && (m == MENU_CAB || m == MENU_IR))
            cab = slot;
    }
    char a[24] = "", c[24] = "";
    if (amp >= 0)
        ui_slot_name(ui, amp, a, sizeof a);
    if (cab >= 0)
        ui_slot_name(ui, cab, c, sizeof c);
    lv_snprintf(sub, sizeof sub, "%s%s%s", a, a[0] && c[0] ? " \xC2\xB7 " : "", c);
    if (!sub[0])
        lv_snprintf(sub, sizeof sub, "%s", T(r->origin == PRESET_USER ? MSG_PRESET_USER : MSG_PRESET_FACTORY));
    theme_set_text(s.subtitle, sub);

    /* the number, and next to it the name over the subtitle: both centred on the area's middle by what is drawn
       of them (the capitals), not by their lines */
    int num_h = lv_font_get_line_height(&font_hero_76), name_h = lv_font_get_line_height(&font_title_40);
    lv_obj_set_pos(s.number, HERO_X, y0 + (hh - num_h) / 2 + 3);
    lv_obj_update_layout(s.number);
    int x = HERO_X + lv_obj_get_width(s.number) + 14;
    int top = y0 + hh / 2 - 35;
    lv_obj_set_pos(s.name, x, top);
    lv_obj_set_width(s.name, UI_W - UI_GUTTER - x);
    lv_obj_set_pos(s.subtitle, x + 2, top + name_h - 3);
    lv_obj_set_width(s.subtitle, UI_W - UI_GUTTER - x - 2);

    refresh_pills(ui);
    refresh_knobs(ui);
}

static int input(struct ui_ctx *ui, const struct input_event *ev)
{
    int d = ui_turned(ev, ENC_MENU);
    if (d) {
        ui_load_preset(ui->rig->index + d);
        return 1;
    }
    for (int i = 0; i < QUICK_COUNT; i++) {
        if (ev->type != IN_TURN || ev->id != ENC_KNOB1 + i)
            continue;
        const struct quick_knob *q = &ui->assign.quick[i];
        if (q->slot == QUICK_VOLUME)
            rig_set_volume(ui->rig, ui->rig->preset.volume + ev->delta);
        else if (q->slot == QUICK_BPM)
            rig_set_bpm(ui->rig, ui->rig->preset.bpm + ev->fast);
        else if (q->slot >= 0)
            rig_param_nudge(ui->rig, q->slot, q->k, ev->fast);
        ui_changed();
        if (ui->current != SCR_PRESET)              /* stomp / scenes: the knobs are not drawn, so show a toast */
            quick_knob_toast(ui, i);
        return 1;
    }
    if (ui_pressed(ev, BTN_MENU) || ui_pressed(ev, BTN_EFX)) {
        ui_tab(SCR_CHAIN);
        return 1;
    }
    if (ui_pressed(ev, BTN_CTRL)) {                 /* the footswitches, pedals, MIDI and quick knobs */
        ui_go(SCR_CONTROL_MAP);
        return 1;
    }
    return 0;
}

const struct screen screen_preset = { create, 0, refresh, input };
