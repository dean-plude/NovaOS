#ifndef STORE_COMMAND_H
#define STORE_COMMAND_H

#define STORE_WINDOW_CLASS L"NovaAppStore"
/* Scalar, non-privileged requests to the App Store's own window. */
#define STORE_WM_COMMAND (WM_APP + 1)

enum StoreCommand {
    STORE_OPEN = 1,
    STORE_UPDATES,
    STORE_REFRESH,
    STORE_CLOSE
};

#endif
