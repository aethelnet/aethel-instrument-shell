#pragma once
#include <clap/clap.h>

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_prep_init(const char *plugin_path);
void aethel_prep_deinit(void);
const void *aethel_prep_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
