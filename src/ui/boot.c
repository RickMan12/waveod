#include "ui/boot.h"
#include "platform/time.h"
#include "ui/images/rfx_logo.h"
#include "ui/theme.h"

/* Intro RFX (aprovada): o metal 'RFX' e revelado da esquerda p/ a direita por uma
   cortina de borda suave; o delineado incandescente ambar surge por cima; o metal
   some, deixando o delineado pulsando (respiro) ate o fim. Toque pula. */

#define FILL_START   150                    /* ms: cortina comeca a abrir */
#define FILL_MS      1200                   /* revelacao lateral do metal */
#define OUT_START    1350                   /* delineado incandescente surge */
#define OUT_MS       650
#define FOUT_START   2000                   /* metal comeca a sumir */
#define FOUT_MS      850
#define PULSE_MS     850                    /* meio-ciclo do respiro (~0.6 Hz) */
#define PULSE_LO     140                    /* opacidade minima do respiro (~0.55) */
#define END_MS       5000

static struct {
    lv_obj_t *screen, *metal, *outline, *cover;
    uint32_t started;
    int running;
} b;

static void set_opa(void *obj, int32_t v)
{
    lv_obj_set_style_image_opa(obj, (lv_opa_t)v, 0);
}

static void set_x(void *obj, int32_t v)
{
    lv_obj_set_x(obj, v);
}

static void animate(void *obj, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t delay, uint32_t ms,
                    lv_anim_path_cb_t path)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

static lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, src);
    lv_obj_set_pos(img, x, y);
    return img;
}

static void touched(lv_event_t *e)
{
    (void)e;
    boot_skip();
}

void boot_start(void)
{
    b.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(b.screen);
    lv_obj_set_style_bg_color(b.screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(b.screen, LV_OPA_COVER, 0);
    lv_obj_clear_flag(b.screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b.screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b.screen, touched, LV_EVENT_PRESSED, 0);

    /* metal embaixo; delineado invisivel por cima; cortina preta no topo cobrindo o metal */
    b.metal = image(b.screen, &rfx_metal, RFX_X, RFX_Y);
    b.outline = image(b.screen, &rfx_outline, RFX_X, RFX_Y);
    set_opa(b.outline, LV_OPA_TRANSP);
    b.cover = image(b.screen, &rfx_cover, RFX_X - RFX_FEATHER, RFX_Y);

    /* 1) revelacao lateral suave: a cortina desliza p/ fora (direita) */
    animate(b.cover, set_x, RFX_X - RFX_FEATHER, RFX_X + RFX_W, FILL_START, FILL_MS, lv_anim_path_ease_in_out);
    /* 2) delineado incandescente surge por cima do metal */
    animate(b.outline, set_opa, LV_OPA_TRANSP, LV_OPA_COVER, OUT_START, OUT_MS, lv_anim_path_ease_out);
    /* 3) metal some, deixando so o delineado */
    animate(b.metal, set_opa, LV_OPA_COVER, LV_OPA_TRANSP, FOUT_START, FOUT_MS, lv_anim_path_ease_in);

    /* 4) respiro do delineado: pulsa pra sempre apos surgir */
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, b.outline);
        lv_anim_set_exec_cb(&a, set_opa);
        lv_anim_set_values(&a, LV_OPA_COVER, PULSE_LO);
        lv_anim_set_delay(&a, OUT_START + OUT_MS);
        lv_anim_set_duration(&a, PULSE_MS);
        lv_anim_set_playback_duration(&a, PULSE_MS);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }

    lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);          /* top bar e avisos esperam */
    lv_screen_load(b.screen);
    b.started = time_ms();
    b.running = 1;
}

int boot_running(void)
{
    return b.running;
}

void boot_skip(void)
{
    if (b.running)
        b.started = time_ms() - END_MS;
}

int boot_done(void)
{
    if (!b.running || time_ms() - b.started < END_MS)
        return 0;
    b.running = 0;
    lv_anim_delete(b.cover, 0);
    lv_anim_delete(b.metal, 0);
    lv_anim_delete(b.outline, 0);                                 /* para o respiro infinito */
    lv_obj_clear_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    return 1;
}
