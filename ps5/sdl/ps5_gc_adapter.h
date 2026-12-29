/*
 * What Nintendo's GameCube adapter (WUP-028, 057e:0337) says and is told, with no USB, no SDL and no console in it,
 * so that ps5/tests/gc_adapter_test.c checks it on the PC. SDL_ps5gamecube.inc does the USB side.
 *
 * The report's layout, the button order and the rumble command are SDL's src/joystick/hidapi/SDL_hidapi_gamecube.c
 * (Simple DirectMedia Layer, Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>, Zlib), rewritten here.
 *
 * SPDX-License-Identifier: Zlib
 */
#ifndef PS5_GC_ADAPTER_H
#define PS5_GC_ADAPTER_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define PS5_GC_PORTS   4
#define PS5_GC_BUTTONS 12 /* A B X Y, left right down up, start Z R L: the order of SDL's driver */
#define PS5_GC_AXES    6  /* stick x y, C-stick x y, L, R: as sent, up and right positive */
#define PS5_GC_REPORT  37 /* 0x21, then 9 bytes a port: state, 2 of buttons, 6 axes */
#define PS5_GC_COMMAND 5  /* 0x11 and a motor byte for each port */
/* Reports in a row with four stick bytes before a port is a controller. The adapter's first reports, and it may be
 * those of a controller just plugged in, have zeros for axes, which must not become a position or an origin. */
#define PS5_GC_SETTLE  10

#define PS5_GC_WIRED    0x10
#define PS5_GC_WIRELESS 0x20
#define PS5_GC_POWER    0x04 /* the adapter's second plug, which feeds the motors */

typedef struct
{
    uint32_t serial;           /* 0: no controller to show; another number for each one that settles */
    uint8_t state;             /* as sent */
    uint8_t settling;
    uint16_t buttons;          /* bit i: joystick button i */
    uint8_t axes[PS5_GC_AXES];
} ps5_gc_port;

typedef struct
{
    ps5_gc_port port[PS5_GC_PORTS];
    uint8_t motor[PS5_GC_PORTS]; /* what each port's motor was asked: 0 stop, 1 run, 2 brake */
    uint32_t serials;
} ps5_gc_adapter;

/* false: not a report, nothing changed */
static inline bool ps5_gc_feed(ps5_gc_adapter *adapter, const uint8_t *report, int length)
{
    if (length != PS5_GC_REPORT || report[0] != 0x21) {
        return false;
    }
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        const uint8_t *slot = report + 1 + 9 * i, *axes = slot + 3;
        ps5_gc_port *port = &adapter->port[i];

        port->state = slot[0];
        if (!(slot[0] & (PS5_GC_WIRED | PS5_GC_WIRELESS))) {
            port->serial = 0;
            port->settling = 0;
            port->buttons = 0;
            memset(port->axes, 0, sizeof port->axes);
            adapter->motor[i] = 0;
            continue;
        }
        if (!port->serial) {
            if (!axes[0] || !axes[1] || !axes[2] || !axes[3]) {
                port->settling = 0;
                continue;
            }
            if (++port->settling < PS5_GC_SETTLE) {
                continue;
            }
            port->serial = ++adapter->serials;
        } else if (!(axes[0] | axes[1] | axes[2] | axes[3])) {
            continue; /* no reading: what was there stays */
        }
        port->buttons = (uint16_t)((slot[1] | slot[2] << 8) & ((1 << PS5_GC_BUTTONS) - 1));
        memcpy(port->axes, axes, PS5_GC_AXES);
    }
    return true;
}

/* The adapter went: every port is empty. The serials go on, so a controller that comes back is a new one. */
static inline void ps5_gc_lost(ps5_gc_adapter *adapter)
{
    const uint32_t serials = adapter->serials;
    memset(adapter, 0, sizeof *adapter);
    adapter->serials = serials;
}

static inline bool ps5_gc_can_rumble(const ps5_gc_port *port)
{
    return (port->state & PS5_GC_WIRED) && (port->state & PS5_GC_POWER);
}

/* SDL's brake mode (SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE_RUMBLE_BRAKE, which aurora sets): (0, 0) brakes and
 * (0, more) lets the motor stop by itself */
static inline uint8_t ps5_gc_motor(uint16_t low, uint16_t high, bool brake)
{
    if (brake && !low) {
        return high ? 0 : 2;
    }
    return low || high;
}

static inline void ps5_gc_command(const ps5_gc_adapter *adapter, uint8_t command[PS5_GC_COMMAND])
{
    command[0] = 0x11;
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        command[1 + i] = ps5_gc_can_rumble(&adapter->port[i]) ? adapter->motor[i] : 0;
    }
}

/* The joystick axis of a byte, as the PC's patched SDL has it ("GameCube adapter: raw axes"): aurora takes the
 * byte back from it */
static inline int16_t ps5_gc_axis(uint8_t byte)
{
    return (int16_t)((byte - 128) * 256);
}

#endif /* PS5_GC_ADAPTER_H */
