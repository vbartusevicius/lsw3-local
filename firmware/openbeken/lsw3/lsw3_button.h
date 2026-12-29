#ifndef LSW3_BUTTON_H
#define LSW3_BUTTON_H

#include <stdbool.h>

// Tenths of a second that the line is low. The Nuvoton times the press and then pulls it low, always for 1 s or for 5 s:
// docs/hardware.md
#define BUTTON_IDLE		20	// not pressed for that long, before a press counts
#define BUTTON_RESTART	5
#define BUTTON_CANCEL	30
#define BUTTON_RESET	40
#define BUTTON_STUCK	80
#define BUTTON_LET_GO	3	// up for that long, before it counts as let go
#define BUTTON_NOISE	3	// a press has two edges, and may have one disturbance more

// A line that nobody drives picks up noise. So it is looked at several times in each step, and only counts when all agree.
typedef enum { BUTTON_UP, BUTTON_DOWN, BUTTON_UNCLEAR } ButtonLine;

typedef enum { BUTTON_NOTHING, BUTTON_DO_RESTART, BUTTON_DO_RESET } ButtonAction;

// Starts as all zeros
typedef struct { unsigned int idle, held, up, unclear; } ButtonState;

// To be called every tenth of a second. Says what to do once, when the line is up again: the bootloader must not find it low.
ButtonAction LSW3_Button_Step(ButtonState* state, ButtonLine line);
// Low for long enough: the settings will be reset
bool LSW3_Button_WillReset(const ButtonState* state);

#endif
