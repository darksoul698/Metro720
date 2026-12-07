#ifndef DASH_FTP_H
#define DASH_FTP_H

#include <stdbool.h>

// Starts the FTP server on a thread of its own; it waits for the network, then listens on port 21.
void ftp_start(void);
// Whether it is listening.
bool ftp_is_up(void);

#endif
