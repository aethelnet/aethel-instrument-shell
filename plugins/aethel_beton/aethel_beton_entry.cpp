#include <clap/clap.h>
#include "aethel_beton_entry.h"

extern "C" {
CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_beton_init,
    aethel_beton_deinit,
    aethel_beton_get_factory
};
}
