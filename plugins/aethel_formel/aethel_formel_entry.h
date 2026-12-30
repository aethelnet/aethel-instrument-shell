#pragma once
#include <clap/clap.h>

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_formel_init(const char *plugin_path);
void aethel_formel_deinit(void);
const void *aethel_formel_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
