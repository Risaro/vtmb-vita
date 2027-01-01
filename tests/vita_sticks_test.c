#include <assert.h>
#include "vita_sticks.h"

static int motion(unsigned fps, int tilt)
{
    struct vita_look s = {.last = 1000000};
    int total = 0;
    for (unsigned i = 1; i <= fps; i++) {
        int dx, dy;
        vita_look_step(&s, 1000000 + 1000000*i/fps, tilt, 0, 1, &dx, &dy);
        total += dx;
        assert(!dy);
    }
    return total;
}

int main(void)
{
    assert(vita_camera_active(1,0,0,0,0));
    assert(vita_camera_active(0,1,0,0,0));
    assert(!vita_camera_active(0,0,0,0,0));
    assert(!vita_camera_active(1,1,4,0,0));
    assert(!vita_camera_active(1,1,0,1,0));
    assert(!vita_camera_active(1,1,0,0,1));
    for (int i = -20; i <= 20; i++) assert(!motion(60,i));
    for (unsigned fps = 10; fps <= 60; fps++) {
        int full = motion(fps,127);
        assert(full >= 2599 && full <= 2600 && motion(fps,-128) == -full);
        assert(motion(fps,23) > 0 && motion(fps,23) < 20);
        assert(motion(fps,64) >= 500 && motion(fps,64) < 540);
    }
    struct vita_look s = {.last = 1};
    int dx,dy;
    vita_look_step(&s, 10000000, 127, 127, 1, &dx, &dy);
    assert(dx == 43 && dy == 30);
    vita_look_step(&s, 10100000, 127, -128, 0, &dx, &dy);
    assert(dx == 26 && dy == -27 && !s.x && !s.y);
    assert(!vita_movement(12,-36,0));
    assert(vita_movement(0,-50,0) == (1|STICK_WALK));
    assert(vita_movement(0,-36,1|STICK_WALK) == (1|STICK_WALK));
    assert(vita_movement(0,-115,1|STICK_WALK) == (1|STICK_WALK));
    assert(vita_movement(0,-120,1|STICK_WALK) == 1);
    assert(vita_movement(0,-115,1) == 1);
    assert(vita_movement(-99,0,2) == (2|STICK_WALK));
    assert(vita_movement(-90,-90,0) == 3);
    assert(vita_movement(64,64,0) == (12|STICK_WALK));
    assert(vita_movement(127,41,0) == 8);
    assert(!vita_movement(0,0,1|STICK_WALK));
}
