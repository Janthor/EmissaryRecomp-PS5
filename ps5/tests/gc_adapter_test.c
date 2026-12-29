/*
 * The GameCube adapter's reports and commands (ps5/sdl/ps5_gc_adapter.h), on the PC: tests/build.sh --host.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <assert.h>
#include <stdio.h>

#include "../sdl/ps5_gc_adapter.h"

/* A report with port 1 as given and the others empty */
static void report(uint8_t out[PS5_GC_REPORT], uint8_t state, uint8_t b1, uint8_t b2, const uint8_t axes[6])
{
    memset(out, 0, PS5_GC_REPORT);
    out[0] = 0x21;
    out[1] = state;
    out[2] = b1;
    out[3] = b2;
    memcpy(out + 4, axes, 6);
    for (int port = 1; port < PS5_GC_PORTS; port++) {
        out[1 + 9 * port] = PS5_GC_POWER;
    }
}

int main(void)
{
    static const uint8_t zeros[6] = { 0 }, rest[6] = { 126, 128, 132, 130, 28, 40 };
    static const uint8_t half[6] = { 126, 128, 0, 0, 0, 0 };
    ps5_gc_adapter adapter = { 0 };
    ps5_gc_port *port = &adapter.port[0];
    uint8_t in[PS5_GC_REPORT], command[PS5_GC_COMMAND];

    report(in, 0x14, 0, 0, rest);
    assert(!ps5_gc_feed(&adapter, in, 36));
    in[0] = 0x22;
    assert(!ps5_gc_feed(&adapter, in, PS5_GC_REPORT));

    /* the console's first reports: all zeros, then the state, then still no axes */
    for (int i = 0; i < 100; i++) {
        report(in, 0x14, 0, 0, i & 1 ? zeros : half);
        assert(ps5_gc_feed(&adapter, in, PS5_GC_REPORT));
        assert(!port->serial);
    }
    for (int i = 1; i <= PS5_GC_SETTLE; i++) {
        report(in, 0x14, 0, 0, rest);
        ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
        assert((port->serial != 0) == (i == PS5_GC_SETTLE));
    }
    assert(port->serial == 1 && !memcmp(port->axes, rest, 6));
    assert(!adapter.port[1].serial);

    /* a later report without axes changes nothing; a single zero byte is a reading */
    report(in, 0x14, 0, 0, zeros);
    ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
    assert(!memcmp(port->axes, rest, 6));
    static const uint8_t left[6] = { 0, 128, 132, 130, 255, 0 };
    report(in, 0x14, 0x81, 0x0f, left);
    ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
    assert(!memcmp(port->axes, left, 6));
    assert(port->buttons == 0x0f81); /* A, up; start, Z, R, L */
    assert(ps5_gc_axis(0) == -32768 && ps5_gc_axis(128) == 0 && ps5_gc_axis(255) == 32512);
    for (int byte = 0; byte < 256; byte++) {
        assert(ps5_gc_axis((uint8_t)byte) / 256 + 128 == byte); /* aurora's way back */
    }

    /* rumble: only a wired controller with the second plug */
    adapter.motor[0] = 1;
    adapter.motor[1] = 1;
    ps5_gc_command(&adapter, command);
    assert(command[0] == 0x11 && command[1] == 1 && !command[2] && !command[3] && !command[4]);
    port->state = 0x10;
    ps5_gc_command(&adapter, command);
    assert(!command[1]);
    port->state = 0x24;
    ps5_gc_command(&adapter, command);
    assert(!command[1]);
    assert(ps5_gc_motor(1, 1, true) == 1 && ps5_gc_motor(0, 0, true) == 2 && ps5_gc_motor(0, 1, true) == 0);
    assert(ps5_gc_motor(0, 0, false) == 0 && ps5_gc_motor(0, 1, false) == 1);

    /* unplugged: empty at once, motor off, and the next one is another */
    adapter.motor[0] = 1;
    report(in, 0x04, 0, 0, zeros);
    ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
    assert(!port->serial && !port->buttons && !adapter.motor[0]);
    for (int i = 0; i < PS5_GC_SETTLE; i++) {
        report(in, 0x10, 0x01, 0, rest);
        ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
    }
    assert(port->serial == 2 && port->buttons == 1);
    ps5_gc_lost(&adapter);
    assert(!port->serial && !port->state && !port->buttons);
    for (int i = 0; i < PS5_GC_SETTLE; i++) {
        report(in, 0x10, 0, 0, rest);
        ps5_gc_feed(&adapter, in, PS5_GC_REPORT);
    }
    assert(port->serial == 3);

    puts("gc_adapter_test: ok");
    return 0;
}
