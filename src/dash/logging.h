// The switch for all the log files. They are off while game:\nolog.txt is there.
#ifndef LOGGING_H
#define LOGGING_H

#include <stdbool.h>

bool logging_on(void);
// Turns the logs on or off from now on, and keeps the choice; false if it couldn't be saved.
bool logging_set(bool on);
// Gives the launchers' folder the same choice: each launcher looks for the marker beside itself.
void logging_for_launchers(void);

#endif
