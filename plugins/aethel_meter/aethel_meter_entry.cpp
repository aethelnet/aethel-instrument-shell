#include "aethel_meter_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_meter_init,
    aethel_meter_deinit,
    aethel_meter_get_factory
};

} // extern "C"
