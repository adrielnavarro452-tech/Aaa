#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include "assets.h"

PSP_MODULE_INFO("PoppyPSP", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH  512
#define SCR_WIDTH  480
#define SCR_HEIGHT 272

static unsigned int __attribute__((aligned(16))) list[262144];

typedef struct {
    unsigned int color;
    float x, y, z;
} Vertex;

typedef struct {
    float x, y, z;
    float yaw;
    int has_key;
    int door_open;
    int power_on;
    int escaped;
    int hit_flash;
    int win_flash;
} Player;

typedef struct {
    float x, z;
    int active;
} Huggy;

static void draw_quad(float x1, float y1, float z1,
                      float x2, float y2, float z2,
                      float x3, float y3, float z3,
                      float x4, float y4, float z4,
                      unsigned int color) {
    Vertex *v = (Vertex*)sceGuGetMemory(6 * sizeof(Vertex));
    v[0] = (Vertex){color, x1, y1, z1};
    v[1] = (Vertex){color, x2, y2, z2};
    v[2] = (Vertex){color, x3, y3, z3};

    v[3] = (Vertex){color, x1, y1, z1};
    v[4] = (Vertex){color, x3, y3, z3};
    v[5] = (Vertex){color, x4, y4, z4};

    sceGuDrawArray(GU_TRIANGLES,
                   GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   6, 0, v);
}

static void draw_box(float cx, float cy, float cz,
                     float wx, float wy, float wz,
                     unsigned int color) {
    float x0 = cx - wx * 0.5f, x1 = cx + wx * 0.5f;
    float y0 = cy - wy * 0.5f, y1 = cy + wy * 0.5f;
    float z0 = cz - wz * 0.5f, z1 = cz + wz * 0.5f;

    draw_quad(x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, color); // front
    draw_quad(x1, y0, z0, x0, y0, z0, x0, y1, z0, x1, y1, z0, color); // back
    draw_quad(x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, color); // left
    draw_quad(x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1, color); // right
    draw_quad(x0, y1, z1, x1, y1, z1, x1, y1, z0, x0, y1, z0, color); // top
}

static int exit_callback(int arg1, int arg2, void *common) {
    sceKernelExitGame();
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

static void init_gu(void) {
    sceGuInit();
    sceGuStart(GU_DIRECT, list);

    sceGuDrawBuffer(GU_PSM_8888, (void*)0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, (void*)(BUF_WIDTH * SCR_HEIGHT * 4), BUF_WIDTH);
    sceGuDepthBuffer((void*)(BUF_WIDTH * SCR_HEIGHT * 4 * 2), BUF_WIDTH);

    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuShadeModel(GU_SMOOTH);
    sceGuDisable(GU_CULL_FACE);

    sceGuFog(FOG_NEAR, FOG_FAR, FOG_COLOR);
    sceGuEnable(GU_FOG);

    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

static void reset_game(Player *p, Huggy *h) {
    p->x = 0.0f;
    p->y = 1.6f;
    p->z = 4.5f;
    p->yaw = 0.0f;
    p->has_key = 0;
    p->door_open = 0;
    p->power_on = 0;
    p->escaped = 0;

    h->x = 0.0f;
    h->z = -27.0f;
    h->active = 0;
}

static void draw_world(const Player *p, const Huggy *h, int frame) {
    // 1. LOBBY (x: [-6, 6], z: [-8, 8])
    draw_quad(-6, 0, -8,  6, 0, -8,  6, 0, 8, -6, 0, 8, 0xFF323238);
    draw_quad(-6, 4, -8,  6, 4, -8,  6, 4, 8, -6, 4, 8, 0xFF1A1A20);
    draw_quad(-6, 0,  8,  6, 0,  8,  6, 4, 8, -6, 4, 8, 0xFF3E404A);
    draw_quad(-6, 0, -8, -6, 0,  8, -6, 4, 8, -6, 4, -8, 0xFF3A3C46);
    draw_quad( 6, 0, -8,  6, 0,  8,  6, 4, 8,  6, 4, -8, 0xFF3A3C46);
    // Front lobby wall split for doorway (x in [-1.5, 1.5])
    draw_quad(-6, 0, -8, -1.5f, 0, -8, -1.5f, 4, -8, -6, 4, -8, 0xFF454852);
    draw_quad( 1.5f, 0, -8, 6, 0, -8, 6, 4, -8, 1.5f, 4, -8, 0xFF454852);
    draw_quad(-1.5f, 3.0f, -8, 1.5f, 3.0f, -8, 1.5f, 4, -8, -1.5f, 4, -8, 0xFF454852);

    // Pedestal + Triangle Key
    if (!p->has_key) {
        draw_box(-3.0f, 0.5f, -2.0f, 0.8f, 1.0f, 0.8f, 0xFF284560);
        float bob = 1.35f + sinf(frame * 0.08f) * 0.08f;
        draw_box(-3.0f, bob, -2.0f, 0.4f, 0.4f, 0.4f, 0xFF00D8FF);
    }

    // Security Door + Hand Panel
    float door_y = p->door_open ? 2.85f : 0.0f;
    unsigned int door_col = p->door_open ? 0xFF22AA44 : 0xFF3333BB;
    draw_quad(-1.5f, door_y, -7.85f, 1.5f, door_y, -7.85f,
               1.5f, door_y + 3.0f, -7.85f, -1.5f, door_y + 3.0f, -7.85f, door_col);
    unsigned int panel_col = p->has_key ? 0xFF00FF66 : 0xFF0044FF;
    draw_box(2.2f, 1.5f, -7.8f, 0.6f, 0.6f, 0.15f, panel_col);

    // 2. HALLWAY (x: [-2.5, 2.5], z: [-18, -8])
    unsigned int hall_ceil = ((frame / 18) % 5 == 0) ? 0xFF101014 : 0xFF22222A;
    draw_quad(-2.5f, 0, -18, 2.5f, 0, -18, 2.5f, 0, -8, -2.5f, 0, -8, 0xFF2A2A32);
    draw_quad(-2.5f, 3.6f, -18, 2.5f, 3.6f, -18, 2.5f, 3.6f, -8, -2.5f, 3.6f, -8, hall_ceil);
    draw_quad(-2.5f, 0, -18, -2.5f, 0, -8, -2.5f, 3.6f, -8, -2.5f, 3.6f, -18, 0xFF343640);
    draw_quad( 2.5f, 0, -18,  2.5f, 0, -8,  2.5f, 3.6f, -8,  2.5f, 3.6f, -18, 0xFF343640);

    // 3. WAREHOUSE (x: [-8, 8], z: [-32, -18])
    draw_quad(-8, 0, -32, 8, 0, -32, 8, 0, -18, -8, 0, -18, 0xFF25252C);
    draw_quad(-8, 5, -32, 8, 5, -32, 8, 5, -18, -8, 5, -18, 0xFF141418);
    draw_quad(-8, 0, -32, 8, 0, -32, 8, 5, -32, -8, 5, -32, 0xFF30323A);
    draw_quad(-8, 0, -32, -8, 0, -18, -8, 5, -18, -8, 5, -32, 0xFF2C2E36);
    draw_quad( 8, 0, -32,  8, 0, -18,  8, 5, -18,  8, 5, -32, 0xFF2C2E36);

    // Breaker Switch on left warehouse wall
    unsigned int breaker_col = p->power_on ? 0xFF00FF44 : 0xFF00DDFF;
    draw_box(-7.5f, 1.5f, -25.0f, 0.5f, 0.8f, 0.8f, breaker_col);

    // Exit Gate on back warehouse wall (turns bright green when power is ON)
    unsigned int exit_col = p->power_on ? 0xFF22EE44 : 0xFF222255;
    draw_quad(-2.0f, 0, -31.8f, 2.0f, 0, -31.8f, 2.0f, 3.2f, -31.8f, -2.0f, 3.2f, -31.8f, exit_col);

    // Warehouse crates for cover
    draw_box(-3.5f, 0.9f, -22.5f, 1.6f, 1.8f, 1.6f, 0xFF3B4D61);
    draw_box( 3.8f, 0.9f, -25.5f, 1.8f, 1.8f, 1.8f, 0xFF3B4D61);

    // 4. HUGGY WUGGY (stylized blue body + red mouth + yellow hands)
    draw_box(h->x, 1.45f, h->z, 0.9f, 2.1f, 0.6f, 0xFFE65018); // bright blue (ABGR)
    draw_box(h->x, 2.75f, h->z, 0.85f, 0.7f, 0.6f, 0xFFE65018); // head
    draw_box(h->x, 2.65f, h->z + 0.32f, 0.45f, 0.18f, 0.08f, 0xFF1010E0); // red smile
    draw_box(h->x - 0.65f, 1.4f, h->z + 0.1f, 0.3f, 1.1f, 0.3f, 0xFF00D8FF); // yellow hand
    draw_box(h->x + 0.65f, 1.4f, h->z + 0.1f, 0.3f, 1.1f, 0.3f, 0xFF00D8FF); // yellow hand
}

static int can_move_to(float nx, float nz, const Player *p) {
    // Lobby bounds
    if (nz >= -7.4f && nz <= 7.2f && nx >= -5.2f && nx <= 5.2f) return 1;
    // Doorway
    if (p->door_open && nz < -7.4f && nz >= -8.6f && nx >= -1.2f && nx <= 1.2f) return 1;
    // Hallway bounds
    if (nz < -8.0f && nz >= -18.2f && nx >= -2.0f && nx <= 2.0f) return 1;
    // Warehouse bounds
    if (nz < -18.0f && nz >= -31.2f && nx >= -7.2f && nx <= 7.2f) return 1;
    return 0;
}

int main(void) {
    setup_callbacks();
    init_gu();

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    Player p = {0};
    Huggy h = {0};
    reset_game(&p, &h);

    SceCtrlData pad;
    int frame = 0;

    while (1) {
        frame++;
        sceCtrlReadBufferPositive(&pad, 1);

        if (pad.Buttons & (PSP_CTRL_LEFT | PSP_CTRL_LTRIGGER))  p.yaw -= 0.045f;
        if (pad.Buttons & (PSP_CTRL_RIGHT | PSP_CTRL_RTRIGGER)) p.yaw += 0.045f;

        float lx = (pad.Lx - 128) / 128.0f;
        float ly = (pad.Ly - 128) / 128.0f;
        float nx = p.x, nz = p.z;
        if (fabsf(lx) > 0.2f || fabsf(ly) > 0.2f) {
            float speed = 0.11f;
            nx += (cosf(p.yaw) * lx - sinf(p.yaw) * ly) * speed;
            nz += (sinf(p.yaw) * lx + cosf(p.yaw) * ly) * speed;
        }

        if (can_move_to(nx, p.z, &p)) p.x = nx;
        if (can_move_to(p.x, nz, &p)) p.z = nz;

        // Interact (X button)
        if (pad.Buttons & PSP_CTRL_CROSS) {
            if (!p.has_key && fabsf(p.x + 3.0f) < 1.8f && fabsf(p.z + 2.0f) < 1.8f) {
                p.has_key = 1;
            }
            if (p.has_key && !p.door_open && fabsf(p.x - 2.2f) < 2.0f && p.z < -4.8f) {
                p.door_open = 1;
            }
            if (!p.power_on && fabsf(p.x + 7.2f) < 2.2f && fabsf(p.z + 25.0f) < 2.2f) {
                p.power_on = 1;
            }
        }

        // Huggy activates once you enter the hallway
        if (p.z < -10.0f) h.active = 1;
        if (h.active) {
            float dx = p.x - h.x;
            float dz = p.z - h.z;
            float dist = sqrtf(dx * dx + dz * dz);
            if (dist > 0.01f) {
                float hspeed = p.power_on ? 0.068f : 0.052f;
                h.x += (dx / dist) * hspeed;
                h.z += (dz / dist) * hspeed;
            }
            // Caught by Huggy -> red flash + reset
            if (dist < 1.25f) {
                p.hit_flash = 25;
                reset_game(&p, &h);
            }
        }

        // Reach green Exit Gate after flipping breaker -> win flash + reset
        if (p.power_on && p.z < -30.2f && fabsf(p.x) < 2.2f) {
            p.win_flash = 45;
            reset_game(&p, &h);
        }

        unsigned int clear_col = FOG_COLOR;
        if (p.hit_flash > 0) { clear_col = 0xFF0000AA; p.hit_flash--; }
        if (p.win_flash > 0) { clear_col = 0xFF22AA33; p.win_flash--; }

        sceGuStart(GU_DIRECT, list);
        sceGuClearColor(clear_col);
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

        sceGumMatrixMode(GU_PROJECTION);
        sceGumLoadIdentity();
        sceGumPerspective(70.0f, 16.0f / 9.0f, 0.5f, 45.0f);

        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        sceGumRotateY(p.yaw);
        ScePspFVector3 pos = {-p.x, -p.y, -p.z};
        sceGumTranslate(&pos);

        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();

        draw_world(&p, &h, frame);

        sceGuFinish();
        sceGuSync(0, 0);
        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
