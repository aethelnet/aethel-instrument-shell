#include "aethel_koerper_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_koerper_init,
    aethel_koerper_deinit,
    aethel_koerper_get_factory
};

} // extern "C"
