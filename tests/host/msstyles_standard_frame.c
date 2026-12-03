#include "theme_model.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END)) return 2;
    long end = ftell(file);
    if (end <= 0 || fseek(file, 0, SEEK_SET)) return 2;
    size_t size = (size_t)end;
    void *bytes = malloc(size);
    if (!bytes || fread(bytes, 1, size, file) != size) return 2;
    fclose(file);

    MsTheme *theme = MsThemeOpen(bytes, size, NULL, NULL);
    static const uint16_t window_name[] = {'W','I','N','D','O','W',0};
    int window = theme ? MsThemeClass(theme, window_name) : -1;
    int result = 0;
    if (window < 0 || !MsThemePartDefined(theme, window, 1, 0)) {
        fprintf(stderr, "standard fixture has no WINDOW caption class/part\n");
        result = 1;
    }
    for (int state = 1; !result && state <= 2; ++state) {
        for (int id = 0x7f01; id <= 0x7f04; ++id) {
            MsProperty property;
            if (MsThemeResolve(theme, window, 1, state, id, &property, NULL)) {
                fprintf(stderr,
                        "standard WINDOW caption state %d unexpectedly defines private Aqua property %#x\n",
                        state, id);
                result = 1;
                break;
            }
        }
    }
    MsThemeClose(theme);
    free(bytes);
    return result;
}
