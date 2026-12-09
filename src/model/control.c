#include "model/control.h"
#include "engine/modulators.h"
#include "midi/midi.h"

static int midi_cc(const struct control *l)
{
    return l->action == CA_MIDI && !(l->flags & CF_PC);
}

static int stateful(const struct control *l)
{
    return l->action == CA_BLOCK || l->action == CA_PARAM || midi_cc(l);
}

static int is_global(const struct rig *r, const struct control *l)
{
    return l >= r->global.c && l < r->global.c + CONTROL_MAX;
}

/* the CC value a MIDI out link sent last + 1 (0 = none yet), by table index; the global table's kept apart */
static int sent_value(const struct rig *r, const struct control *l)
{
    return is_global(r, l) ? r->global_sent[l - r->global.c] : r->midi_sent[l - r->preset.controls.c];
}

/* a MIDI out link's control change at `value` (always, or only when it differs from the last one sent) */
static void send_cc(struct rig *r, const struct control *l, float value, int always)
{
    int v = (int)(value + 0.5f);
    uint8_t *sent = is_global(r, l) ? &r->global_sent[l - r->global.c] : &r->midi_sent[l - r->preset.controls.c];
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    if (!always && *sent == v + 1)
        return;
    *sent = (uint8_t)(v + 1);
    uint8_t msg[3] = { (uint8_t)(0xB0 | (l->slot & 15)), (uint8_t)(l->arg & 127), (uint8_t)v };
    midi_send(msg, 3);
}

static void send_pc(const struct control *l)
{
    uint8_t msg[2] = { (uint8_t)(0xC0 | (l->slot & 15)), (uint8_t)(l->arg & 127) };
    midi_send(msg, 2);
}

/* ---------------------------------------------------------------- footswitch modes */

int control_alternate(const struct rig *r, int key, int mode)
{
    if (key < 0 || key >= CK_KEYS)
        return 0;
    const struct preset_controls *c = r->preset.controls.keymode[key] & KM_SET(mode) ? &r->preset.controls
                                                                                    : &r->global;
    return (c->keymode[key] & mode) != 0;
}

int control_alt(const struct rig *r, int key, int mode)
{
    return key >= 0 && key < CK_KEYS && (r->alt_keys >> key & 1) && control_alternate(r, key, mode);
}

void control_alt_flip(struct rig *r, int key)
{
    if (key >= 0 && key < CK_KEYS)
        r->alt_keys ^= (uint8_t)(1u << key);
}

int control_keymode(const struct preset_controls *c, int key, int mode, int global)
{
    if (key < 0 || key >= CK_KEYS)
        return 0;
    if (!global && !(c->keymode[key] & KM_SET(mode)))
        return -1;
    return (c->keymode[key] & mode) != 0;
}

int control_edit_alternate(const struct rig *r, const struct preset_controls *c, int key, int mode)
{
    int v = control_keymode(c, key, mode, c == &r->global);
    return (v < 0 ? control_keymode(&r->global, key, mode, 1) : v) == 1;
}

void control_set_keymode(struct preset_controls *c, int key, int mode, int value)
{
    if (key < 0 || key >= CK_KEYS)
        return;
    uint8_t m = (uint8_t)(c->keymode[key] & ~(mode | KM_SET(mode)));
    if (value >= 0)
        m |= (uint8_t)(KM_SET(mode) | (value ? mode : 0));
    c->keymode[key] = m;
}

/* What a key's links play as (the links that act): 0 = a FREE key's (those without CF_ALT, every kind of press),
   1 / 2 = an ALTERNATE key's first / second function (without / with CF_ALT, press links only); -1 = none (the
   second function of a FREE key). */
static int layer(const struct rig *r, int key, int mode, int alt)
{
    if (!control_alternate(r, key, mode))
        return alt ? -1 : 0;
    return alt ? 2 : 1;
}

/* the links of a press group in a layer: press and momentary links, or the long press ones */
static int in_group(const struct control *l, int key, int mode, int hold, int layer)
{
    if (layer < 0 || l->key != key || !(l->modes & mode) || ((l->flags & CF_ALT) != 0) != (layer == 2))
        return 0;
    if (layer)
        return !hold && l->when == CW_PRESS;
    return hold ? l->when == CW_HOLD : l->when != CW_HOLD;
}

static int usable(const struct rig *r, const struct control *l)
{
    if (l->action == CA_NOTHING)
        return 0;
    if (l->action == CA_MOD)                /* an ADSR to trigger */
        return l->arg < MOD_COUNT && r->preset.mods.m[l->arg].type == MOD_ADSR;
    return (l->action != CA_BLOCK && l->action != CA_PARAM) || rig_slot_used(r, l->slot);
}

static const struct preset_controls *table_of(const struct rig *r, int key, int mode, int hold, int lay)
{
    const struct preset_controls *c = &r->preset.controls;
    for (int i = 0; i < c->count; i++)
        if (in_group(&c->c[i], key, mode, hold, lay))
            return c;
    return &r->global;
}

const struct preset_controls *control_table_alt(const struct rig *r, int key, int mode, int hold, int alt)
{
    return table_of(r, key, mode, hold, layer(r, key, mode, alt));
}

const struct preset_controls *control_table(const struct rig *r, int key, int mode, int hold)
{
    return control_table_alt(r, key, mode, hold, control_alt(r, key, mode));
}

uint8_t *control_colours(struct preset_controls *c, int mode)
{
    return mode == CM_SCENE ? c->scene_colour : c->colour;
}

int control_colour(const struct rig *r, int key, int mode)
{
    if (key < 0 || key >= CK_KEYS)
        return 0;
    /* the preset's own, else the global table's (whichever table plays the key's links: a factory preset's scene
       keys play the global ones) */
    const struct preset_controls *p = &r->preset.controls, *g = &r->global;
    int own = (mode == CM_SCENE ? p->scene_colour : p->colour)[key] & 7;
    return own ? own : (mode == CM_SCENE ? g->scene_colour : g->colour)[key] & 7;
}

int control_from_global(const struct rig *r, int key, int mode, int hold, int alt)
{
    int lay = layer(r, key, mode, alt);
    const struct preset_controls *c = table_of(r, key, mode, hold, lay);
    if (c != &r->global)
        return 0;
    for (int i = 0; i < c->count; i++)
        if (in_group(&c->c[i], key, mode, hold, lay))
            return 1;
    return 0;
}

/* the layer the key plays now */
static int playing(const struct rig *r, int key, int mode)
{
    return layer(r, key, mode, control_alt(r, key, mode));
}

int control_acts(const struct rig *r, const struct control *l, int mode, int global)
{
    int key = l->key;
    int alternate = global ? control_keymode(&r->global, key, mode, 1) == 1 : control_alternate(r, key, mode);
    int lay = !alternate ? 0 : r->alt_keys >> key & 1 ? 2 : 1;
    if (!global && l->when == CW_HOLD && key < CK_KEYS && control_gates(r, key, mode))
        return 0;                           /* a key holding an ADSR's gate has no long press */
    return in_group(l, key, mode, l->when == CW_HOLD, lay);
}

/* the state a stateful link shows: the block's switch, the parameter (or the CC value sent last; none = off)
   nearer its `on` value */
static int link_state(const struct rig *r, const struct control *l)
{
    if (l->action == CA_BLOCK)
        return (r->preset.slot[l->slot].on != 0) != (l->arg != 0);
    int sent = l->action == CA_MIDI ? sent_value(r, l) : 0;
    if (l->action == CA_MIDI && !sent)
        return 0;
    float v = l->action == CA_MIDI ? (float)(sent - 1) : r->preset.slot[l->slot].knobs[l->arg];
    float d_on = v - l->on, d_off = v - l->off;
    return d_on * d_on <= d_off * d_off;
}

static void apply(struct rig *r, const struct control *l, int state)
{
    if (l->action == CA_BLOCK)
        rig_set_on(r, l->slot, state != (l->arg != 0));
    else if (l->action == CA_MIDI)
        send_cc(r, l, state ? l->on : l->off, 1);
    else {
        r->preset_wide++;                   /* a link's values: never captured into a scene */
        rig_knob_set(r, l->slot, l->arg, state ? l->on : l->off);
        r->preset_wide--;
    }
}

/* a link that just runs: a program change, a modulator's tap, or a function / scene for the caller */
static void run_link(const struct control *l, control_run_fn run, void *ctx)
{
    if (l->action == CA_MIDI)
        send_pc(l);
    else if (l->action == CA_MOD)
        mods_tap(l->arg);
    else if (run)
        run(ctx, l);
}

static int state_of(const struct rig *r, int key, int mode, int hold, int lay)
{
    const struct preset_controls *c = table_of(r, key, mode, hold, lay);
    for (int i = 0; i < c->count; i++)
        if (in_group(&c->c[i], key, mode, hold, lay) && stateful(&c->c[i]) && usable(r, &c->c[i]))
            return link_state(r, &c->c[i]);
    return -1;
}

int control_state(const struct rig *r, int key, int mode, int hold)
{
    return state_of(r, key, mode, hold, playing(r, key, mode));
}

int control_press(struct rig *r, int key, int mode, int hold, control_run_fn run, void *ctx)
{
    int lay = playing(r, key, mode);
    const struct preset_controls *c = table_of(r, key, mode, hold, lay);
    int state = state_of(r, key, mode, hold, lay), n = 0;
    uint32_t loads = r->loads;              /* a link may load a preset (a PRESET / BANK function): that overwrites
                                               r->preset.controls, which c points into, so stop before reading the
                                               new preset's links as if they were this one's (a second jump) */
    for (int i = 0; i < c->count; i++) {
        const struct control *l = &c->c[i];
        if (!in_group(l, key, mode, hold, lay) || l->when == CW_MOMENT || !usable(r, l))
            continue;
        if (stateful(l))
            apply(r, l, !state);
        else
            run_link(l, run, ctx);
        n++;
        if (r->loads != loads)
            break;
    }
    return n;
}

int control_moment(struct rig *r, int key, int mode, int down, control_run_fn run, void *ctx)
{
    int lay = playing(r, key, mode);
    const struct preset_controls *c = table_of(r, key, mode, 0, lay);
    int n = 0;
    uint32_t loads = r->loads;              /* as control_press: a link that loads a preset invalidates c */
    if (!down)                              /* the gates it holds, links or not (the preset or mode may have changed) */
        mods_key_up(key);
    for (int i = 0; i < c->count; i++) {
        const struct control *l = &c->c[i];
        if (!in_group(l, key, mode, 0, lay) || l->when != CW_MOMENT || !usable(r, l))
            continue;
        if (l->action == CA_MOD) {
            if (down)
                mods_key(l->arg, key, 1);
        } else if (stateful(l))
            apply(r, l, down);
        else if (down)
            run_link(l, run, ctx);
        n++;
        if (r->loads != loads)
            break;
    }
    return n;
}

const struct control *control_first(const struct rig *r, int key, int mode, int hold, int action)
{
    int lay = playing(r, key, mode);
    const struct preset_controls *c = table_of(r, key, mode, hold, lay);
    for (int i = 0; i < c->count; i++)
        if (in_group(&c->c[i], key, mode, hold, lay) && (action == CA_NONE || c->c[i].action == action) &&
            usable(r, &c->c[i]))
            return &c->c[i];
    return 0;
}

int control_count(const struct rig *r, int key, int mode, int hold, int action)
{
    int lay = playing(r, key, mode);
    const struct preset_controls *c = table_of(r, key, mode, hold, lay);
    int n = 0;
    for (int i = 0; i < c->count; i++)
        n += in_group(&c->c[i], key, mode, hold, lay) && (action == CA_NONE || c->c[i].action == action) &&
             usable(r, &c->c[i]);
    return n;
}

int control_gates(const struct rig *r, int key, int mode)
{
    int lay = playing(r, key, mode);
    const struct preset_controls *c = table_of(r, key, mode, 0, lay);
    for (int i = 0; i < c->count; i++)
        if (in_group(&c->c[i], key, mode, 0, lay) && c->c[i].action == CA_MOD && c->c[i].when == CW_MOMENT &&
            usable(r, &c->c[i]))
            return 1;
    return 0;
}

/* ---------------------------------------------------------------- pedals */

#define HEEL 0.02f                          /* below this the pedal is at the heel */

float control_curve(int curve, float x)
{
    x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    if (curve == CC_SLOW)
        return x * x;
    if (curve == CC_FAST)
        return 1.0f - (1.0f - x) * (1.0f - x);
    return x;
}

int control_knob(const struct rig *r, const struct control *l);

/* a parameter or MIDI out CC link of a pedal / MIDI key at pos 0..1, along its curve: 1 when it is one */
static int sweep(struct rig *r, const struct control *l, float pos)
{
    float v = l->off + (l->on - l->off) * control_curve(l->curve, pos);
    if (midi_cc(l)) {
        send_cc(r, l, v, 0);
        return 1;
    }
    if (l->action != CA_PARAM)
        return 0;
    int knob = control_knob(r, l);
    if (knob >= 0)
        rig_knob_glide(r, l->slot, knob, v);
    return 1;
}

int control_knob(const struct rig *r, const struct control *l)
{
    if (!rig_slot_used(r, l->slot))
        return -1;
    if (l->flags & CF_ORDER)
        return rig_param_knob(r, l->slot, l->arg);
    return l->arg < PRESET_KNOBS ? l->arg : -1;
}

void control_exp(struct rig *r, int key, float pos, uint32_t now)
{
    if (!CK_IS_PEDAL(key))
        return;
    const struct preset_controls *c = control_table(r, key, CM_ALL, 0);
    uint32_t *heel = &r->heel_at[key - CK_EXP1A];
    int at_heel = pos < HEEL;
    if (!at_heel)
        *heel = 0;
    else if (!*heel)
        *heel = now ? now : 1;
    r->performing++;
    for (int i = 0; i < c->count; i++) {
        const struct control *l = &c->c[i];
        if (l->key != key || !usable(r, l) || sweep(r, l, pos))
            continue;
        if (l->action == CA_BLOCK && l->arg == 1 && !at_heel)
            rig_set_on(r, l->slot, 1);
    }
    r->performing--;
}

int control_midi(struct rig *r, int cc, int value, control_run_fn run, void *ctx)
{
    int key = CK_MIDI + cc, high = value >= 64, n = 0;
    if (!CK_MIDI_CC_OK(cc))
        return 0;
    const struct preset_controls *c = control_table(r, key, CM_ALL, 0);
    r->performing++;
    for (int i = 0; i < c->count; i++) {
        const struct control *l = &c->c[i];
        if (l->key != key || !usable(r, l))
            continue;
        if (l->action == CA_MOD)            /* the gate open from 64 up */
            mods_key(l->arg, key, high);
        else if (!sweep(r, l, (float)value / 127.0f)) {
            if (l->action == CA_BLOCK)
                rig_set_on(r, l->slot, high != (l->arg != 0));
            else if (high)
                run_link(l, run, ctx);
            else
                continue;
        }
        n++;
    }
    r->performing--;
    return n;
}

int control_exp_tick(struct rig *r, uint32_t now)
{
    const struct preset_controls *c = &r->preset.controls;
    int changed = 0;
    for (int p = 0; p < 3; p++) {
        uint32_t *heel = &r->heel_at[p];
        if (!*heel || now - *heel < AUTO_OFF_MS)
            continue;
        *heel = 0;
        r->performing++;
        for (int i = 0; i < c->count; i++) {
            const struct control *l = &c->c[i];
            if (l->key == CK_EXP1A + p && l->action == CA_BLOCK && l->arg == 1 && rig_slot_used(r, l->slot) &&
                r->preset.slot[l->slot].on) {
                rig_set_on(r, l->slot, 0);
                changed = 1;
            }
        }
        r->performing--;
    }
    return changed;
}

/* the blocks that follow EXP 1's group `key` */
static void group_blocks(struct rig *r, int key, int on)
{
    const struct preset_controls *c = &r->preset.controls;
    for (int i = 0; i < c->count; i++) {
        const struct control *l = &c->c[i];
        if (l->key != key || !rig_slot_used(r, l->slot))
            continue;
        int menu = r->preset.slot[l->slot].menu;
        if ((l->action == CA_BLOCK && l->arg == 0) ||
            (l->action == CA_PARAM && (menu == MENU_VOL || menu == MENU_WAH)))
            rig_set_on(r, l->slot, on);
    }
}

void control_exp_group(struct rig *r, int from_key, int to_key)
{
    group_blocks(r, from_key, 0);
    group_blocks(r, to_key, 1);
}

/* ---------------------------------------------------------------- editing */

int control_set_param(const struct rig *r, struct control *l, int k)
{
    struct rig_param p;
    if (rig_param(r, l->slot, k, &p) != 0 || p.def.idx >= PRESET_KNOBS)
        return -1;
    l->action = CA_PARAM;
    l->arg = (uint8_t)p.def.idx;
    l->flags &= (uint8_t)~(CF_ORDER | CF_PC);
    if (CK_SWEEPS(l->key)) {
        l->off = p.def.min;
        l->on = p.def.max;
    } else {
        l->off = p.value;
        l->on = p.value < p.def.max ? p.def.max : p.def.min;
    }
    return 0;
}

int control_add_param(struct rig *r, int key, int modes, int when, int slot, int k)
{
    /* the toe switch, the pedals, MIDI: every mode, pressed; the external footswitches every mode, any press */
    struct control l = { .key = (uint8_t)key, .modes = (uint8_t)(CK_EVERY_MODE(key) ? CM_ALL : modes),
                         .when = (uint8_t)(CK_PRESS_ONLY(key) ? CW_PRESS : when), .action = CA_PARAM, .slot = (int8_t)slot,
                         .curve = CC_LINEAR };
    struct preset_controls *c = &r->preset.controls;
    if (key < 0 || !CK_VALID(key) || control_set_param(r, &l, k) != 0 || preset_control_add(c, &l) != 0)
        return -1;
    return c->count - 1;
}

void control_set_midi(struct control *l, int program)
{
    int channel = l->action == CA_MIDI ? l->slot & 15 : 0;
    l->action = CA_MIDI;
    l->slot = (int8_t)channel;
    l->arg = (uint8_t)(program ? 0 : CK_IS_MIDI(l->key) ? l->key - CK_MIDI : 80);
    l->flags = (uint8_t)((l->flags & CF_ALT) | (program ? CF_PC : 0));
    l->off = 0.0f;
    l->on = 127.0f;
}

int control_param_index(const struct rig *r, const struct control *l, struct rig_param *out)
{
    int knob = l->action == CA_PARAM ? control_knob(r, l) : -1;
    for (int k = 0; knob >= 0 && k < rig_param_count(r, l->slot); k++)
        if (rig_param(r, l->slot, k, out) == 0 && out->def.idx == knob)
            return k;
    return -1;
}

int control_find_param(const struct rig *r, int slot, int knob, int from)
{
    const struct preset_controls *c = &r->preset.controls;
    for (int i = from < 0 ? 0 : from; i < c->count; i++)
        if (c->c[i].action == CA_PARAM && c->c[i].slot == slot && control_knob(r, &c->c[i]) == knob)
            return i;
    return -1;
}
