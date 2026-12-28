#include "aethel_zerfall_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_zerfall_init,
    aethel_zerfall_deinit,
    aethel_zerfall_get_factory
};

} // extern "C"
