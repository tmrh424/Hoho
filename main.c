#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspdebug.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

PSP_MODULE_INFO("RocketArenaPSP", 0, 1, 1);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH (512)
#define SCR_WIDTH (480)
#define SCR_HEIGHT (272)

// أبعاد الملعب والكرة (مطابقة لثوابت لعبة HTML الأصلية)
#define FIELD_L 40.0f
#define FIELD_W 26.0f
#define GOAL_W  7.0f
#define GOAL_H  7.0f
#define BALL_R  2.4f

static unsigned int __attribute__((aligned(16))) list[262144];

typedef struct {
    unsigned int color;
    float x, y, z;
} Vertex;

// المجسمات ثلاثية الأبعاد (مكعب للسيارات والأرضية والجدران)
Vertex __attribute__((aligned(16))) cubeVertices[36] = {
    // وجه أمامي
    {0xffffffff, -0.5f, -0.5f,  0.5f}, {0xffffffff,  0.5f, -0.5f,  0.5f}, {0xffffffff,  0.5f,  0.5f,  0.5f},
    {0xffffffff, -0.5f, -0.5f,  0.5f}, {0xffffffff,  0.5f,  0.5f,  0.5f}, {0xffffffff, -0.5f,  0.5f,  0.5f},
    // وجه خلفي
    {0xcccccccc,  0.5f, -0.5f, -0.5f}, {0xcccccccc, -0.5f, -0.5f, -0.5f}, {0xcccccccc, -0.5f,  0.5f, -0.5f},
    {0xcccccccc,  0.5f, -0.5f, -0.5f}, {0xcccccccc, -0.5f,  0.5f, -0.5f}, {0xcccccccc,  0.5f,  0.5f, -0.5f},
    // وجه علوي
    {0xeeeeeeee, -0.5f,  0.5f,  0.5f}, {0xeeeeeeee,  0.5f,  0.5f,  0.5f}, {0xeeeeeeee,  0.5f,  0.5f, -0.5f},
    {0xeeeeeeee, -0.5f,  0.5f,  0.5f}, {0xeeeeeeee,  0.5f,  0.5f, -0.5f}, {0xeeeeeeee, -0.5f,  0.5f, -0.5f},
    // وجه سفلي
    {0x99999999, -0.5f, -0.5f, -0.5f}, {0x99999999,  0.5f, -0.5f, -0.5f}, {0x99999999,  0.5f, -0.5f,  0.5f},
    {0x99999999, -0.5f, -0.5f, -0.5f}, {0x99999999,  0.5f, -0.5f,  0.5f}, {0x99999999, -0.5f, -0.5f,  0.5f},
    // يمين
    {0xdddddddd,  0.5f, -0.5f,  0.5f}, {0xdddddddd,  0.5f, -0.5f, -0.5f}, {0xdddddddd,  0.5f,  0.5f, -0.5f},
    {0xdddddddd,  0.5f, -0.5f,  0.5f}, {0xdddddddd,  0.5f,  0.5f, -0.5f}, {0xdddddddd,  0.5f,  0.5f,  0.5f},
    // يسار
    {0xbbbbbbbb, -0.5f, -0.5f, -0.5f}, {0xbbbbbbbb, -0.5f, -0.5f,  0.5f}, {0xbbbbbbbb, -0.5f,  0.5f,  0.5f},
    {0xbbbbbbbb, -0.5f, -0.5f, -0.5f}, {0xbbbbbbbb, -0.5f,  0.5f,  0.5f}, {0xbbbbbbbb, -0.5f,  0.5f, -0.5f},
};

// هياكل البيانات
typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float h;       // زاوية الاتجاه
    float boost;   // طاقة البوست 0 - 100
    int team;      // 0 أزرق، 1 برتقالي
    int ai;        // 0 لاعب، 1 بوت
    int dj;        // القفزة المزدوجة
    int bo;        // حالة البوست
    int dr;        // حالة التفحيط
} Car;

typedef struct {
    float x, y, z;
    float vx, vy, vz;
} Ball;

Car cars[2];
Ball ball;
int score[2] = {0, 0};
float timeLeft = 120.0f;
int ballCam = 1;
int goalPause = 0;
float goalTimer = 0.0f;
int running = 1;

// دوال الخروج من PSP
int exit_callback(int arg1, int arg2, void *common) {
    running = 0;
    return 0;
}
int CallbackThread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}
int SetupCallbacks(void) {
    int thid = sceKernelCreateThread("update_thread", CallbackThread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
    return thid;
}

float clampf(float v, float a, float b) {
    return v < a ? a : (v > b ? b : v);
}

void kickoff() {
    cars[0] = (Car){-18.0f, 0.0f, 0.0f, 0, 0, 0, 0.0f, 34.0f, 0, 0, 0, 0, 0};
    cars[1] = (Car){ 18.0f, 0.0f, 0.0f, 0, 0, 0, 3.14159f, 34.0f, 1, 1, 0, 0, 0};
    ball = (Ball){0.0f, BALL_R, 0.0f, 0.0f, 0.0f, 0.0f};
}

// رسم مكعب بأبعاد ولون محدد
void drawBox(float x, float y, float z, float sx, float sy, float sz, float rotY, unsigned int color) {
    sceGumPushMatrix();
    ScePspFVector3 pos = {x, y, z};
    ScePspFVector3 scale = {sx, sy, sz};
    sceGumTranslate(&pos);
    sceGumRotateY(rotY);
    sceGumScale(&scale);

    sceGuColor(color);
    sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 36, 0, cubeVertices);
    sceGumPopMatrix();
}

// تحديث فيزياء السيارة (منقولة من دالة stepCar في كود HTML)
void stepCar(Car *c, float steer, float throttle, int boostBtn, int driftBtn, int jumpPressed, float dt) {
    int onGround = (c->y <= 0.01f);
    int bo = (boostBtn && c->boost > 0.0f);
    float maxN = c->ai ? 24.0f : 30.0f;
    float maxB = c->ai ? 38.0f : 46.0f;

    float fx = cosf(c->h);
    float fz = sinf(c->h);
    float rx = -fz;
    float rz = fx;

    float fw = c->vx * fx + c->vz * fz;
    float lt = c->vx * rx + c->vz * rz;

    int dr = (onGround && driftBtn && fabsf(fw) > 9.0f);
    float turnRate = (dr ? 3.6f : 2.8f) / (1.0f + fabsf(fw) / (dr ? 42.0f : 28.0f));
    c->h += steer * turnRate * dt * (onGround ? 1.0f : 0.55f);

    if (onGround) {
        fw += throttle * 38.0f * dt;
        if (fabsf(throttle) < 0.05f) fw -= fw * 1.4f * dt;
        lt *= expf(-(dr ? 1.2f : 9.0f) * dt);
        if (dr) fw -= fw * 0.1f * dt;
    }

    if (bo) {
        fw += (c->ai ? 55.0f : 70.0f) * dt;
        c->boost = fmaxf(0.0f, c->boost - 33.0f * dt);
    } else if (onGround && c->boost < 100.0f) {
        c->boost = fminf(100.0f, c->boost + 6.0f * dt); // شحن تدريجي للبوست
    }

    float mx = bo ? maxB : maxN;
    if (fw > mx) fw = bo ? mx : fmaxf(mx, fw - 25.0f * dt);
    if (fw < -18.0f) fw = -18.0f;

    c->vx = fx * fw + rx * lt;
    c->vz = fz * fw + rz * lt;
    c->bo = bo;
    c->dr = dr;

    // القفز والقفزة المزدوجة (Double Jump / Flip)
    if (jumpPressed) {
        if (onGround) {
            c->vy = 12.0f;
        } else if (!c->dj) {
            c->dj = 1;
            if (fabsf(throttle) > 0.3f || fabsf(steer) > 0.3f) {
                float a = fabsf(throttle) > 0.3f ? (throttle > 0 ? 1.0f : -1.0f) : 0.0f;
                float b = (a == 0.0f) ? (steer > 0 ? 1.0f : -1.0f) : 0.0f;
                c->vx += fx * a * 18.0f + rx * b * 18.0f;
                c->vz += fz * a * 18.0f + rz * b * 18.0f;
                c->vy = fmaxf(c->vy, 4.0f);
            } else {
                c->vy = 11.0f;
            }
        }
    }

    c->vy -= 34.0f * dt;
    if (bo && !onGround) c->vy += 28.0f * dt;
    c->y += c->vy * dt;

    if (c->y < 0.0f) { c->y = 0.0f; c->vy = 0.0f; c->dj = 0; }
    if (c->y > 18.0f) { c->y = 18.0f; c->vy = 0.0f; }

    c->x += c->vx * dt;
    c->z += c->vz * dt;

    if (fabsf(c->x) > FIELD_L - 2.0f) { c->x = (c->x > 0 ? 1 : -1) * (FIELD_L - 2.0f); c->vx *= 0.5f; }
    if (fabsf(c->z) > FIELD_W - 2.0f) { c->z = (c->z > 0 ? 1 : -1) * (FIELD_W - 2.0f); c->vz *= 0.5f; }
}

// ذكاء اصطناعي للخصم (منقول من دالة ai في كود HTML)
void stepAI(Car *c, float dt) {
    float tx = ball.x + ball.vx * 0.2f;
    float tz = ball.z + ball.vz * 0.2f;
    if (c->x < ball.x) {
        tx = ball.x + 10.0f;
        tz = ball.z * 0.6f;
    }
    float df = atan2f(tz - c->z, tx - c->x) - c->h;
    df = atan2f(sinf(df), cosf(df));
    float steer = clampf(df * 2.2f, -1.0f, 1.0f);
    float throttle = fabsf(df) > 2.3f ? -0.6f : 1.0f;
    int boost = (fabsf(df) < 0.25f && hypotf(tx - c->x, tz - c->z) > 14.0f);
    int jump = (hypotf(ball.x - c->x, ball.z - c->z) < 6.0f && ball.y > 1.5f && c->y == 0.0f);
    stepCar(c, steer, throttle, boost, 0, jump, dt);
}

// فيزياء الكرة والتصادم
void stepBall(float dt) {
    ball.vy -= 26.0f * dt;
    ball.x += ball.vx * dt;
    ball.y += ball.vy * dt;
    ball.z += ball.vz * dt;

    if (ball.y < BALL_R) {
        ball.y = BALL_R;
        if (ball.vy < 0) ball.vy = -ball.vy * 0.72f;
        if (fabsf(ball.vy) < 2.0f) ball.vy = 0.0f;
        ball.vx *= (1.0f - 0.3f * dt);
        ball.vz *= (1.0f - 0.3f * dt);
    }
    if (ball.y > 18.0f) { ball.y = 18.0f; ball.vy *= -0.6f; }

    int inGoal = (fabsf(ball.z) < GOAL_W && ball.y < GOAL_H + BALL_R);
    if (fabsf(ball.x) > FIELD_L - BALL_R) {
        if (inGoal) {
            if (fabsf(ball.x) > FIELD_L + BALL_R * 0.4f && !goalPause) {
                score[ball.x > 0 ? 0 : 1]++;
                goalPause = 1;
                goalTimer = 2.2f;
            }
            if (fabsf(ball.x) > FIELD_L + 8.0f - BALL_R) {
                ball.x = (ball.x > 0 ? 1 : -1) * (FIELD_L + 8.0f - BALL_R);
                ball.vx *= -0.4f;
            }
        } else {
            ball.x = (ball.x > 0 ? 1 : -1) * (FIELD_L - BALL_R);
            ball.vx *= -0.75f;
        }
    }
    if (fabsf(ball.z) > FIELD_W - BALL_R) {
        ball.z = (ball.z > 0 ? 1 : -1) * (FIELD_W - BALL_R);
        ball.vz *= -0.75f;
    }

    // تصادم السيارات مع الكرة
    for (int i = 0; i < 2; i++) {
        Car *c = &cars[i];
        float dx = ball.x - c->x;
        float dy = ball.y - (c->y + 0.9f);
        float dz = ball.z - c->z;
        float d = sqrtf(dx*dx + dy*dy + dz*dz);
        float Rr = BALL_R + 1.6f;
        if (d < Rr && d > 0.001f) {
            float nx = dx / d, ny = dy / d, nz = dz / d;
            float rel = (ball.vx - c->vx)*nx + (ball.vy - c->vy)*ny + (ball.vz - c->vz)*nz;
            if (rel < 0) {
                float k = -rel * 1.45f + 6.0f;
                ball.vx += nx * k + c->vx * 0.2f;
                ball.vy += ny * k + 2.5f;
                ball.vz += nz * k + c->vz * 0.2f;
            }
            ball.x = c->x + nx * Rr;
            ball.y = fmaxf(BALL_R, (c->y + 0.9f) + ny * Rr);
            ball.z = c->z + nz * Rr;
        }
    }
}

int main(int argc, char* argv[]) {
    SetupCallbacks();
    pspDebugScreenInit();

    // تهيئة معالج الرسوميات GU في PSP
    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void*)0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, (void*)0x88000, BUF_WIDTH);
    sceGuDepthBuffer((void*)0x110000, BUF_WIDTH);
    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuFrontFace(GU_CW);
    sceGuShadeModel(GU_SMOOTH);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    SceCtrlData pad, oldPad;
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceCtrlReadBufferPositive(&oldPad, 1);

    kickoff();
    float dt = 1.0f / 60.0f;

    while (running) {
        sceCtrlReadBufferPositive(&pad, 1);

        // أزرار التحكم الخاصة بجهاز PSP:
        // عصا الأنالوج أو الأسهم: التوجيه
        // R: تسارع للأمام | L: رجوع للخلف
        // X (Cross): قفزة | O (Circle): بوست | Square: تفحيط | Triangle: كاميرا الكرة
        float ax = (pad.Lx - 128) / 128.0f;
        if (fabsf(ax) < 0.2f) ax = 0.0f;
        if (pad.Buttons & PSP_CTRL_LEFT) ax = -1.0f;
        if (pad.Buttons & PSP_CTRL_RIGHT) ax = 1.0f;

        float throttle = 0.0f;
        if (pad.Buttons & PSP_CTRL_RTRIGGER || pad.Buttons & PSP_CTRL_UP) throttle = 1.0f;
        if (pad.Buttons & PSP_CTRL_LTRIGGER || pad.Buttons & PSP_CTRL_DOWN) throttle = -1.0f;

        int boostBtn = (pad.Buttons & PSP_CTRL_CIRCLE) ? 1 : 0;
        int driftBtn = (pad.Buttons & PSP_CTRL_SQUARE) ? 1 : 0;
        int jumpPressed = ((pad.Buttons & PSP_CTRL_CROSS) && !(oldPad.Buttons & PSP_CTRL_CROSS)) ? 1 : 0;

        if ((pad.Buttons & PSP_CTRL_TRIANGLE) && !(oldPad.Buttons & PSP_CTRL_TRIANGLE)) {
            ballCam = !ballCam;
        }
        oldPad = pad;

        if (goalPause) {
            goalTimer -= dt;
            if (goalTimer <= 0.0f) {
                goalPause = 0;
                kickoff();
            }
        } else {
            timeLeft -= dt;
            if (timeLeft <= 0.0f) {
                timeLeft = 120.0f;
                score[0] = score[1] = 0;
                kickoff();
            }
            stepCar(&cars[0], ax, throttle, boostBtn, driftBtn, jumpPressed, dt);
            stepAI(&cars[1], dt);
            stepBall(dt);
        }

        // بدء الرسم ثلاثي الأبعاد
        sceGuStart(GU_DIRECT, list);
        sceGuClearColor(0xff0f0603); // خلفية السماء الليلية
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

        sceGumMatrixMode(GU_PROJECTION);
        sceGumLoadIdentity();
        sceGumPerspective(75.0f, 16.0f / 9.0f, 0.5f, 300.0f);

        // تحديث الكاميرا (تتبع السيارة أو الكرة)
        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        Car *p = &cars[0];
        float dx = cosf(p->h), dz = sinf(p->h);
        if (ballCam) {
            float ex = ball.x - p->x, ez = ball.z - p->z;
            float l = sqrtf(ex*ex + ez*ez) + 0.001f;
            dx = ex / l; dz = ez / l;
        }
        ScePspFVector3 eye = {p->x - dx * 13.0f, 5.8f + p->y * 0.4f, p->z - dz * 13.0f};
        ScePspFVector3 center = {
            ballCam ? p->x + (ball.x - p->x) * 0.55f : p->x + dx * 12.0f,
            ballCam ? 1.5f + ball.y * 0.5f : 2.0f,
            ballCam ? p->z + (ball.z - p->z) * 0.55f : p->z + dz * 12.0f
        };
        ScePspFVector3 up = {0.0f, 1.0f, 0.0f};
        sceGumLookAt(&eye, &center, &up);

        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();

        // 1. رسم أرضية الملعب (نصف أزرق ونصف برتقالي)
        drawBox(-FIELD_L / 2.0f, -0.2f, 0.0f, FIELD_L, 0.4f, FIELD_W * 2.0f, 0.0f, 0xff552211);
        drawBox( FIELD_L / 2.0f, -0.2f, 0.0f, FIELD_L, 0.4f, FIELD_W * 2.0f, 0.0f, 0xff112855);
        // خط المنتصف
        drawBox(0.0f, 0.02f, 0.0f, 0.4f, 0.05f, FIELD_W * 2.0f, 0.0f, 0xffffffff);

        // 2. رسم الجدران والمرميين
        drawBox(0.0f, 3.0f,  FIELD_W, FIELD_L * 2.0f, 6.0f, 0.4f, 0.0f, 0xff883322);
        drawBox(0.0f, 3.0f, -FIELD_W, FIELD_L * 2.0f, 6.0f, 0.4f, 0.0f, 0xff883322);
        // مرمى أزرق (يسار) ومرمى برتقالي (يمين)
        drawBox(-FIELD_L - 3.0f, GOAL_H / 2.0f, 0.0f, 6.0f, GOAL_H, GOAL_W * 2.0f, 0.0f, 0xffff7b2d);
        drawBox( FIELD_L + 3.0f, GOAL_H / 2.0f, 0.0f, 6.0f, GOAL_H, GOAL_W * 2.0f, 0.0f, 0xff1f8aff);

        // 3. رسم الكرة
        drawBox(ball.x, ball.y, ball.z, BALL_R * 1.8f, BALL_R * 1.8f, BALL_R * 1.8f, ball.x * 0.2f, 0xffffffff);

        // 4. رسم السيارات
        for (int i = 0; i < 2; i++) {
            Car *c = &cars[i];
            unsigned int bodyCol = (c->team == 0) ? 0xffff7b2d : 0xff1f8aff; // ABGR format in PSP
            // هيكل السيارة
            drawBox(c->x, c->y + 0.7f, c->z, 3.4f, 0.8f, 1.8f, -c->h, bodyCol);
            // مقصورة القيادة
            drawBox(c->x, c->y + 1.3f, c->z, 1.6f, 0.6f, 1.4f, -c->h, 0xff221111);
            // لهب البوست
            if (c->bo) {
                drawBox(c->x - cosf(c->h) * 2.3f, c->y + 0.7f, c->z - sinf(c->h) * 2.3f, 1.5f, 0.4f, 0.5f, -c->h, 0xff3da2ff);
            }
        }

        sceGuFinish();
        sceGuSync(0, 0);

        // طباعة واجهة المعلومات (HUD) أعلى الشاشة
        pspDebugScreenSetOffset((int)0x88000);
        pspDebugScreenSetXY(2, 1);
        pspDebugScreenPrintf("BLUE: %d  |  TIME: %02d:%02d  |  ORANGE: %d    BOOST: %d%%   CAM: %s",
            score[0], (int)timeLeft / 60, (int)timeLeft % 60, score[1], (int)cars[0].boost, ballCam ? "BALL" : "CAR");

        if (goalPause) {
            pspDebugScreenSetXY(28, 16);
            pspDebugScreenPrintf("=== G O A L ! ===");
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
