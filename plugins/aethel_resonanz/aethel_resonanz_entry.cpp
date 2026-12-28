#include <clap/clap.h>
#include "aethel_resonanz_entry.h"

extern "C" {
CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_resonanz_init,
    aethel_resonanz_deinit,
    aethel_resonanz_get_factory
};
}
