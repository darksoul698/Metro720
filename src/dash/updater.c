#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "update_request.h"
#include "xsdk/log.h"
#include "xsdk/xam.h"

static int swap_file(const char *live, const char *incoming, const char *backup)
{
        if (access(incoming, F_OK) != 0)
                return 0;
        (void)remove(backup);
        if (access(live, F_OK) == 0 && rename(live, backup) != 0) {
                xsdk_log_write("updater: failed to back up %s", live);
                return -1;
        }
        if (rename(incoming, live) != 0) {
                xsdk_log_write("updater: failed to install %s, restoring backup", live);
                (void)rename(backup, live);
                return -1;
        }
        xsdk_log_write("updater: updated %s", live);
        return 1;
}

int main(void)
{
        UpdateRequest req;
        memset(&req, 0, sizeof req);
        const int has_req = (xsdk_launch_data(&req, sizeof req) == (int)sizeof req && req.magic == UPDATE_MAGIC);

        (void)swap_file("game:/Metrodash.xex", "game:/Metrodash.new.xex", "game:/Metrodash.bak.xex");
        (void)swap_file("game:/bluetooth.xex", "game:/bluetooth.new.xex", "game:/bluetooth.bak.xex");
        (void)swap_file("game:/exfat.xex", "game:/exfat.new.xex", "game:/exfat.bak.xex");

        req.dash_path[sizeof req.dash_path - 1] = '\0';
        const char *target = (has_req && req.dash_path[0]) ? req.dash_path : "game:/Metrodash.xex";
        xsdk_log_write("updater: relaunching %s", target);
        const int rc = xsdk_launch(target, NULL, 0);
        xsdk_log_write("updater: xsdk_launch returned %d", rc);
        return 1;
}
