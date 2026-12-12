/*
 * SA Latch v1.0 — Enganche del hacha espada con la descarga elemental (MHGU 1.4.0, MHGURecomp + Forge).
 *
 * Cuando la estocada de la descarga elemental conecta con un monstruo grande, el cazador se cuelga de la
 * parte golpeada (cápsula de colisión del propio juego) y la sigue durante todo el bucle de la descarga y la
 * explosión final, como el enganche de Rise. Después se suelta y el juego hace la caída y el aterrizaje.
 *
 * Acciones del cazador (medidas en el juego): 16:20 estocada -> 16:22 / 16:46 bucle -> 16:10 explosión
 * (16:23 si termina en el aire). Caída = grupo 4, reacción a golpe = grupo 64.
 *
 * Direcciones (main+...) del ejecutable 1.4.0:
 *   0x2AB670 cambio de acción del cazador     0x176AD0 golpe dado por el cazador
 *   0x021A90 actualización de cámara (después de mover y empujar a los actores)
 *   0x0710B0 lista de cápsulas del monstruo   0x16DE70 cápsula -> coordenadas del mundo
 *
 * Opciones: app:/nativeNX/plugins/sa_latch.ini (mismo directorio que el .nro).
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint16_t major, minor, patch; char name[64]; } PluginInitParam;
typedef struct { void *target, *detour, *original, *context; void **ctx_cell; bool has_ctx; } Hook;

extern uint32_t forge_mem_getMainTextAddr(void);
extern Hook forge_hook_create(void *target, void *detour, void **original);
extern void forge_log(int level, const char *format, ...);
extern void *fopen(const char *, const char *);
extern uint32_t fread(void *, uint32_t, uint32_t, void *);
extern int fclose(void *);

#define EXPORT __attribute__((visibility("default")))
#define RD(type, at) (*(volatile type *)(uintptr_t)(at))
#define TAG "[sa-latch] "
/* El config.ini de Forge suele dejar pasar solo errores: por eso se usa el nivel 3. */
#define NOTE(...) forge_log(3, TAG __VA_ARGS__)
#define LOG(...) do { if (cfg.log && log_lines < 4000) { ++log_lines; forge_log(3, TAG __VA_ARGS__); } } while (0)

enum {
    OFF_ACTION_CHANGE = 0x2ab670, OFF_HUNTER_HIT = 0x176ad0, OFF_CAMERA = 0x021a90,
    OFF_BODY_RECORDS = 0x0710b0, OFF_BODY_TRANSFORM = 0x16de70,
    PROLOGUE_ACTION_CHANGE = 0xe92d47f0, PROLOGUE_HUNTER_HIT = 0xe92d4ff0, PROLOGUE_CAMERA = 0xe92d4070,
    ALREADY_HOOKED = 0xe51ff004,           /* ldr pc, [pc, #-4]: otro plugin ya lo enganchó (Forge los encadena) */

    ACTOR_POS = 0x40, ACTOR_ROT = 0x50, ACTOR_TYPE = 0x0d, ACTOR_TYPE_ENEMY = 0x4c,
    PL_GROUP = 0x2506, PL_ACTION = 0x250a, PL_FLOOR_Y = 0x10f0,
    PL_EQUIPMENT = 0x13c4, EQ_WEAPON_TYPE = 0x4d4, WEAPON_SWITCH_AXE = 8,
    EN_STATUS = 0x1428, EN_HP = 0x17b0,
    ATK_ACTOR = 0x0c, ATK_ACTOR_KIND = 0x10,
    BODY_RECORD_SIZE = 44, BODY_RECORD_LIMIT = 96, BODY_SKIP_FLAGS = 0x8152,

    GROUP_WEAPON = 16, ACT_THRUST = 20, ACT_LOOP_A = 22, ACT_LOOP_B = 46, ACT_FINISH = 10, ACT_FINISH_AIR = 23,
    GROUP_FALL = 4, GROUP_HIT_REACTION = 64,
    MAX_LATCH_FRAMES = 60 * 15,            /* seguro: nunca más de ~15 s enganchado */
    HAND_REACH = 80,                       /* distancia de las manos por delante del cazador */
    EASE_FRAMES = 10,                      /* fotogramas de transición hasta quedar colgado */
};

/* ---------- Opciones ---------- */

static struct {
    bool enabled, super_armor, log;
    float finish_frames, body_gap, hand_height, max_part_distance;
} cfg = {
    .enabled = true, .super_armor = true, .log = false,
    .finish_frames = 36.0f, .body_gap = 25.0f, .hand_height = 110.0f, .max_part_distance = 120.0f,
};

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool same_key(const char *a, uint32_t alen, const char *b)
{
    uint32_t i = 0;
    for (; i < alen && b[i]; ++i)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return i == alen && !b[i];
}

static bool parse_number(const char *s, uint32_t len, float *out)
{
    uint32_t i = 0;
    bool negative = false, digits = false;
    float value = 0.0f, scale = 0.1f;
    if (i < len && (s[i] == '-' || s[i] == '+'))
        negative = s[i++] == '-';
    for (; i < len && s[i] >= '0' && s[i] <= '9'; ++i, digits = true)
        value = value * 10.0f + (float)(s[i] - '0');
    if (i < len && (s[i] == '.' || s[i] == ','))
        for (++i; i < len && s[i] >= '0' && s[i] <= '9'; ++i, digits = true, scale *= 0.1f)
            value += (float)(s[i] - '0') * scale;
    if (!digits || i != len)
        return false;
    *out = negative ? -value : value;
    return true;
}

static float clamp(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void apply_option(const char *key, uint32_t klen, const char *val, uint32_t vlen)
{
    float v;
    if (!parse_number(val, vlen, &v))
        return;
    if (same_key(key, klen, "activado"))
        cfg.enabled = v != 0.0f;
    else if (same_key(key, klen, "supercoraza"))
        cfg.super_armor = v != 0.0f;
    else if (same_key(key, klen, "registro"))
        cfg.log = v != 0.0f;
    else if (same_key(key, klen, "fotogramasexplosion"))
        cfg.finish_frames = clamp(v, 0.0f, 300.0f);
    else if (same_key(key, klen, "separacion"))
        cfg.body_gap = clamp(v, -50.0f, 200.0f);
    else if (same_key(key, klen, "alturamanos"))
        cfg.hand_height = clamp(v, 0.0f, 250.0f);
    else if (same_key(key, klen, "distanciamaxparte"))
        cfg.max_part_distance = clamp(v, 0.0f, 1000.0f);
}

static bool load_config(void)
{
    static char text[4096];
    void *file = fopen("app:/nativeNX/plugins/sa_latch.ini", "rb");
    if (!file)
        return false;
    uint32_t size = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[size] = 0;
    for (uint32_t i = 0; i < size;) {
        uint32_t start = i;
        while (i < size && text[i] != '\n')
            ++i;
        uint32_t end = i++;
        while (start < end && (text[start] == ' ' || text[start] == '\t' || (uint8_t)text[start] >= 0xef))
            ++start;                                   /* espacios y marca BOM */
        if (start >= end || text[start] == ';' || text[start] == '#' || text[start] == '[')
            continue;
        uint32_t eq = start;
        while (eq < end && text[eq] != '=')
            ++eq;
        if (eq >= end)
            continue;
        uint32_t kend = eq, vstart = eq + 1, vend = end;
        while (kend > start && (text[kend - 1] == ' ' || text[kend - 1] == '\t'))
            --kend;
        while (vstart < vend && (text[vstart] == ' ' || text[vstart] == '\t'))
            ++vstart;
        for (uint32_t k = vstart; k < vend; ++k)
            if (text[k] == ';' || text[k] == '#') {
                vend = k;
                break;
            }
        while (vend > vstart && (text[vend - 1] == ' ' || text[vend - 1] == '\t' || text[vend - 1] == '\r'))
            --vend;
        apply_option(text + start, kend - start, text + vstart, vend - vstart);
    }
    return true;
}

/* ---------- Juego ---------- */

typedef uint32_t (*ActionChangeFn)(uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint32_t (*HunterHitFn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint32_t (*ActorFn)(uint32_t);
typedef uint32_t (*BodyTransformFn)(uint32_t, uint32_t, const void *, void *);

typedef struct {
    _Alignas(16) float a[4], b[4];
    float radius;
} BodyShape;

typedef struct {
    uint16_t bone_a, bone_b, shape, flags;
    float radius;
    _Alignas(16) float a[4], b[4];
    uint32_t use_actor_scale;
    float scale;
} BodyTransform;

_Static_assert(__builtin_offsetof(BodyShape, radius) == 32, "forma de cápsula del mundo");
_Static_assert(__builtin_offsetof(BodyTransform, a) == 16 && __builtin_offsetof(BodyTransform, scale) == 52,
               "entrada de la transformación de cápsula");

static uint32_t main_base;
static ActionChangeFn original_action_change;
static HunterHitFn original_hunter_hit;
static ActorFn original_camera;
static uint32_t log_lines;
static uint32_t pending_fall;       /* cazador al que pasar a caída tras soltar (se hace en forge_onUpdate) */

static struct {
    uint32_t player, target;
    float ground_local[3];          /* posición inicial en el marco de giro del monstruo */
    float min_height;               /* altura mínima de los pies respecto al monstruo */
    uint32_t record;                /* índice de la cápsula elegida */
    uint16_t bone_a, bone_b;        /* identidad de la cápsula, comprobada cada fotograma */
    float t;                        /* punto del eje de la cápsula (0 = a, 1 = b) */
    float side_x, side_z;           /* lado por el que cuelga, en el marco de giro del monstruo */
    uint32_t frames, finish_frames, blocked_fall, blocked_hits;
    bool armed, active;
} latch;

static bool valid_pointer(uint32_t p)
{
    return p >= 0x08000000u && p < 0xa8000000u && (p & 3u) == 0;
}

static int32_t whole(float value)
{
    return (int32_t)value;
}

static float square_root(float x)
{
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}

static bool is_switch_axe_hunter(uint32_t player)
{
    if (!valid_pointer(player))
        return false;
    uint32_t equipment = RD(uint32_t, player + PL_EQUIPMENT);
    return valid_pointer(equipment) && RD(uint8_t, equipment + EQ_WEAPON_TYPE) == WEAPON_SWITCH_AXE;
}

static bool monster_alive(uint32_t enemy)
{
    return valid_pointer(enemy) && RD(uint8_t, enemy + ACTOR_TYPE) == ACTOR_TYPE_ENEMY
        && valid_pointer(RD(uint32_t, enemy + EN_STATUS)) && RD(int32_t, enemy + EN_HP) > 0;
}

static bool in_discharge(uint32_t player)
{
    if (RD(uint16_t, player + PL_GROUP) != GROUP_WEAPON)
        return false;
    uint16_t a = RD(uint16_t, player + PL_ACTION);
    return a == ACT_THRUST || a == ACT_LOOP_A || a == ACT_LOOP_B;
}

static bool in_finisher(uint32_t player)
{
    uint16_t a = RD(uint16_t, player + PL_ACTION);
    return RD(uint16_t, player + PL_GROUP) == GROUP_WEAPON && (a == ACT_FINISH || a == ACT_FINISH_AIR);
}

/* Rumbo horizontal (seno, coseno) del cuaternión del actor (x, y, z, w en +0x50). */
static bool heading(uint32_t actor, float *s, float *c)
{
    float qx = RD(float, actor + ACTOR_ROT), qy = RD(float, actor + ACTOR_ROT + 4);
    float qz = RD(float, actor + ACTOR_ROT + 8), qw = RD(float, actor + ACTOR_ROT + 12);
    float fx = 2.0f * (qx * qz + qw * qy);
    float fz = 1.0f - 2.0f * (qx * qx + qy * qy);
    float len = square_root(fx * fx + fz * fz);
    if (!(len > 0.001f))
        return false;
    *s = fx / len;
    *c = fz / len;
    return true;
}

static void set_heading(uint32_t actor, float s, float c)
{
    float half_c = square_root(0.5f * (1.0f + c));
    float half_s = half_c > 0.001f ? s / (2.0f * half_c) : 1.0f;
    RD(float, actor + ACTOR_ROT) = 0.0f;
    RD(float, actor + ACTOR_ROT + 4) = half_s;
    RD(float, actor + ACTOR_ROT + 8) = 0.0f;
    RD(float, actor + ACTOR_ROT + 12) = half_c;
}

/* Cápsula número `index` del monstruo en coordenadas del mundo. 0 si no es utilizable. */
static uint32_t body_shape(uint32_t enemy, uint32_t index, BodyShape *out, uint32_t *record_out)
{
    uint32_t record = ((ActorFn)(main_base + OFF_BODY_RECORDS))(enemy);
    if (!valid_pointer(record))
        return 0;
    for (uint32_t i = 0; i < index; ++i, record += BODY_RECORD_SIZE)
        if (RD(uint16_t, record) == 0xffff)
            return 0;
    if (RD(uint16_t, record) == 0xffff)
        return 0;
    uint16_t flags = RD(uint16_t, record + 10);
    if (flags & BODY_SKIP_FLAGS)
        return 0;
    BodyTransform body = {
        .bone_a = RD(uint16_t, record), .bone_b = RD(uint16_t, record + 2),
        .shape = RD(uint16_t, record + 4), .flags = (flags >> 12) & 1,
        .radius = RD(float, record + 16), .use_actor_scale = 1, .scale = 1.0f,
    };
    for (uint32_t axis = 0; axis < 3; ++axis) {
        body.a[axis] = RD(float, record + 20 + axis * 4);
        body.b[axis] = RD(float, record + 32 + axis * 4);
    }
    uint32_t kind = ((BodyTransformFn)(main_base + OFF_BODY_TRANSFORM))(body.flags, enemy, &body, out);
    if (kind < 1 || kind > 3 || !(out->radius >= 5.0f && out->radius <= 1200.0f))
        return 0;
    if (kind == 1)
        for (int i = 0; i < 3; ++i)
            out->b[i] = out->a[i];
    if (record_out)
        *record_out = record;
    return kind;
}

static float closest_t(const BodyShape *shape, const float q[3])
{
    float len2 = 0.0f, dot = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float ab = shape->b[i] - shape->a[i];
        len2 += ab * ab;
        dot += ab * (q[i] - shape->a[i]);
    }
    return len2 > 0.01f ? clamp(dot / len2, 0.0f, 1.0f) : 0.0f;
}

static void point_on(const BodyShape *shape, float t, float out[3])
{
    for (int i = 0; i < 3; ++i)
        out[i] = shape->a[i] + (shape->b[i] - shape->a[i]) * t;
}

/* Elige la cápsula de la parte golpeada más cercana a las manos; si queda lejos, la más cercana. */
static bool choose_capsule(uint32_t player, uint32_t target, int32_t part, float ms, float mc)
{
    float hs = 0.0f, hc = 1.0f;
    heading(player, &hs, &hc);
    float px = RD(float, player + ACTOR_POS), pz = RD(float, player + ACTOR_POS + 8);
    float hand[3] = {px + hs * HAND_REACH, RD(float, player + ACTOR_POS + 4) + cfg.hand_height, pz + hc * HAND_REACH};
    float best = 1e30f;
    bool found = false;
    for (int pass = 0; pass < 2 && !(found && best <= cfg.max_part_distance); ++pass) {
        uint32_t base = ((ActorFn)(main_base + OFF_BODY_RECORDS))(target);
        if (!valid_pointer(base))
            return false;
        for (uint32_t i = 0; i < BODY_RECORD_LIMIT && RD(uint16_t, base + i * BODY_RECORD_SIZE) != 0xffff; ++i) {
            uint32_t record = base + i * BODY_RECORD_SIZE;
            if (pass == 0 && (int32_t)RD(uint8_t, record + 8) != part)
                continue;
            BodyShape shape;
            if (!body_shape(target, i, &shape, 0))
                continue;
            float t = closest_t(&shape, hand), p[3], d2 = 0.0f;
            point_on(&shape, t, p);
            for (int k = 0; k < 3; ++k)
                d2 += (hand[k] - p[k]) * (hand[k] - p[k]);
            float surface = square_root(d2) - shape.radius;
            if (surface >= best)
                continue;
            best = surface;
            found = true;
            latch.record = i;
            latch.bone_a = RD(uint16_t, record);
            latch.bone_b = RD(uint16_t, record + 2);
            latch.t = t;
            float sx = px - p[0], sz = pz - p[2];
            float len = square_root(sx * sx + sz * sz);
            if (len < 1.0f) {
                sx = -hs;
                sz = -hc;
                len = 1.0f;
            }
            sx /= len;
            sz /= len;
            latch.side_x = sx * mc - sz * ms;   /* mundo -> marco del monstruo */
            latch.side_z = sx * ms + sz * mc;
        }
    }
    if (found)
        LOG("capsula %u parte=%d superficie=%d", latch.record, part, whole(best));
    return found;
}

static void release(const char *why)
{
    if (latch.active) {
        uint32_t p = latch.player;
        LOG("suelto (%s) tras %u fotogramas, explosion=%u caidas_bloqueadas=%u golpes_bloqueados=%u", why,
            latch.frames, latch.finish_frames, latch.blocked_fall, latch.blocked_hits);
        /* Si el juego quiso pasar a caída y la bloqueamos, pedirla ahora que se suelta en el aire. */
        if (latch.blocked_fall && RD(float, p + ACTOR_POS + 4) - RD(float, p + PL_FLOOR_Y) > 15.0f)
            pending_fall = p;
    }
    latch.active = false;
    latch.armed = false;
    latch.player = latch.target = 0;
}

static void begin_latch(uint32_t player, uint32_t target, int32_t part)
{
    float ms, mc;
    if (!heading(target, &ms, &mc))
        return;
    float dx = RD(float, player + ACTOR_POS) - RD(float, target + ACTOR_POS);
    float dy = RD(float, player + ACTOR_POS + 4) - RD(float, target + ACTOR_POS + 4);
    float dz = RD(float, player + ACTOR_POS + 8) - RD(float, target + ACTOR_POS + 8);
    if (!choose_capsule(player, target, part, ms, mc))
        return;
    latch.ground_local[0] = dx * mc - dz * ms;
    latch.ground_local[1] = dy;
    latch.ground_local[2] = dx * ms + dz * mc;
    latch.min_height = dy;
    latch.player = player;
    latch.target = target;
    latch.frames = latch.finish_frames = latch.blocked_fall = latch.blocked_hits = 0;
    latch.armed = false;
    latch.active = true;
    pending_fall = 0;
    LOG("enganche monstruo=%08x parte=%d", target, part);
}

/* Coloca al cazador colgado de la cápsula. */
static void snap(void)
{
    uint32_t p = latch.player, t = latch.target;
    if (!is_switch_axe_hunter(p)) {
        release("sin hacha espada");
        return;
    }
    if (!in_discharge(p) && (!in_finisher(p) || (float)latch.finish_frames > cfg.finish_frames)) {
        release("fin de la descarga");
        return;
    }
    if (!monster_alive(t)) {
        release("monstruo no valido");
        return;
    }
    float ms, mc;
    BodyShape shape;
    uint32_t record = 0;
    if (!heading(t, &ms, &mc) || !body_shape(t, latch.record, &shape, &record)
            || RD(uint16_t, record) != latch.bone_a || RD(uint16_t, record + 2) != latch.bone_b) {
        release("capsula perdida");
        return;
    }
    float mx = RD(float, t + ACTOR_POS), my = RD(float, t + ACTOR_POS + 4), mz = RD(float, t + ACTOR_POS + 8);
    float ground[3] = {
        mx + latch.ground_local[0] * mc + latch.ground_local[2] * ms,
        my + latch.ground_local[1],
        mz - latch.ground_local[0] * ms + latch.ground_local[2] * mc,
    };
    float anchor[3];
    point_on(&shape, latch.t, anchor);
    float sx = latch.side_x * mc + latch.side_z * ms;    /* marco del monstruo -> mundo */
    float sz = -latch.side_x * ms + latch.side_z * mc;
    float hang[3] = {
        anchor[0] + sx * (shape.radius + cfg.body_gap),
        anchor[1] - cfg.hand_height,
        anchor[2] + sz * (shape.radius + cfg.body_gap),
    };
    if (hang[1] < my + latch.min_height)
        hang[1] = my + latch.min_height;                 /* nunca por debajo del suelo inicial */
    float k = clamp((float)latch.frames / (float)EASE_FRAMES, 0.0f, 1.0f);
    k = k * k * (3.0f - 2.0f * k);
    float want[3];
    for (int i = 0; i < 3; ++i)
        want[i] = ground[i] + (hang[i] - ground[i]) * k;
    float jx = want[0] - RD(float, p + ACTOR_POS), jz = want[2] - RD(float, p + ACTOR_POS + 8);
    if (jx * jx + jz * jz > 2500.0f * 2500.0f) {
        release("salto demasiado grande");
        return;
    }
    for (int i = 0; i < 3; ++i)
        RD(float, p + ACTOR_POS + 4 * i) = want[i];
    set_heading(p, -sx, -sz);
}

static uint32_t on_action_change(uint32_t player, uint32_t group, uint32_t action, uint32_t flags)
{
    uint16_t g = group & 0xffffu, a = action & 0xffffu;
    if (latch.active && player == latch.player) {
        bool fall = g == GROUP_FALL, hit = cfg.super_armor && g == GROUP_HIT_REACTION;
        if (fall || hit) {                   /* mientras cuelga: ni caída ni reacción a golpes */
            ++*(fall ? &latch.blocked_fall : &latch.blocked_hits);
            return 0;
        }
    }
    if (g == GROUP_WEAPON && a == ACT_THRUST && is_switch_axe_hunter(player)) {
        latch.armed = true;                  /* una sola vez por descarga */
        latch.player = player;
    }
    return original_action_change(player, group, action, flags);
}

static uint32_t on_hunter_hit(uint32_t manager, uint32_t attack, uint32_t target, uint32_t a3,
                              uint32_t a4, uint32_t a5, uint32_t part_info, uint32_t a7)
{
    if (latch.armed && !latch.active && valid_pointer(attack) && RD(uint8_t, attack + ATK_ACTOR_KIND) == 0) {
        uint32_t player = RD(uint32_t, attack + ATK_ACTOR);
        if (player == latch.player && is_switch_axe_hunter(player)
                && RD(uint16_t, player + PL_GROUP) == GROUP_WEAPON && RD(uint16_t, player + PL_ACTION) == ACT_THRUST
                && monster_alive(target))
            begin_latch(player, target, valid_pointer(part_info) ? (int32_t)RD(uint16_t, part_info + 8) : -1);
    }
    return original_hunter_hit(manager, attack, target, a3, a4, a5, part_info, a7);
}

EXPORT void forge_onUpdate(float dt)
{
    (void)dt;
    if (!main_base)
        return;
    if (pending_fall) {
        uint32_t p = pending_fall;
        pending_fall = 0;
        if (!latch.active && is_switch_axe_hunter(p) && RD(uint16_t, p + PL_GROUP) == GROUP_WEAPON
                && RD(float, p + ACTOR_POS + 4) - RD(float, p + PL_FLOOR_Y) > 15.0f)
            original_action_change(p, GROUP_FALL, 1, 0);
    }
    if (latch.armed && !latch.active && valid_pointer(latch.player) && !in_discharge(latch.player))
        latch.armed = false;                 /* la descarga terminó sin conectar */
    if (!latch.active)
        return;
    if (++latch.frames > MAX_LATCH_FRAMES) {
        release("tiempo maximo");
        return;
    }
    if (in_finisher(latch.player))
        ++latch.finish_frames;
    snap();
}

/* La cámara se actualiza después de mover y empujar a los actores: colocar aquí evita el retraso. */
static uint32_t on_camera(uint32_t camera)
{
    if (latch.active)
        snap();
    return original_camera(camera);
}

EXPORT void forge_onLoad(PluginInitParam *params)
{
    params->major = 1;
    params->minor = 5;
    params->patch = 0;
    static const char name[] = "SA Latch v1.0 (enganche del hacha espada)";
    for (unsigned i = 0; i < sizeof(name); ++i)
        params->name[i] = name[i];
}

static bool entry_ok(uint32_t offset, uint32_t prologue)
{
    uint32_t v = RD(uint32_t, main_base + offset);
    return v == prologue || v == ALREADY_HOOKED;
}

EXPORT void forge_onInit(void)
{
    bool loaded = load_config();
    if (!cfg.enabled) {
        NOTE("desactivado en sa_latch.ini");
        return;
    }
    main_base = forge_mem_getMainTextAddr();
    if (!entry_ok(OFF_ACTION_CHANGE, PROLOGUE_ACTION_CHANGE) || !entry_ok(OFF_HUNTER_HIT, PROLOGUE_HUNTER_HIT)
            || !entry_ok(OFF_CAMERA, PROLOGUE_CAMERA)) {
        NOTE("version del juego no reconocida (se necesita MHGU 1.4.0); plugin desactivado");
        main_base = 0;
        return;
    }
    uint32_t base = main_base;
    main_base = 0;                           /* no actuar hasta tener los tres ganchos */
    forge_hook_create((void *)(base + OFF_ACTION_CHANGE), (void *)on_action_change, (void **)&original_action_change);
    forge_hook_create((void *)(base + OFF_HUNTER_HIT), (void *)on_hunter_hit, (void **)&original_hunter_hit);
    forge_hook_create((void *)(base + OFF_CAMERA), (void *)on_camera, (void **)&original_camera);
    if (!original_action_change || !original_hunter_hit || !original_camera) {
        NOTE("no se pudieron crear los ganchos; plugin desactivado");
        return;
    }
    main_base = base;
    NOTE("v1.0 cargado (opciones %s, supercoraza %d)", loaded ? "de sa_latch.ini" : "por defecto", cfg.super_armor);
}
