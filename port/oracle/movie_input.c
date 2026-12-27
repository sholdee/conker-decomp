/* Minimal Mupen64Plus controller bridge for the original-game input recorder. */
#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_common.h"
#include "m64p_plugin.h"

static unsigned (*sample)(int port);
static unsigned portMask;

void movie_set_input(unsigned (*callback)(int), unsigned mask) {
    sample = callback;
    portMask = mask;
}

m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *context,
                             void (*debug)(void *, int, const char *)) {
    (void)core;
    (void)context;
    (void)debug;
    return M64ERR_SUCCESS;
}

m64p_error CALL PluginShutdown(void) { return M64ERR_SUCCESS; }

m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api,
                                const char **name, int *capabilities) {
    if (type) *type = M64PLUGIN_INPUT;
    if (version) *version = 0x010000;
    if (api) *api = 0x020100;
    if (name) *name = "Conker input movie";
    if (capabilities) *capabilities = 0;
    return M64ERR_SUCCESS;
}

void CALL InitiateControllers(CONTROL_INFO info) {
    for (unsigned port = 0; port < 4; port++) {
        info.Controls[port].Present = !!(portMask & (1u << port));
        info.Controls[port].RawData = 0;
        info.Controls[port].Plugin = PLUGIN_NONE;
        info.Controls[port].Type = CONT_TYPE_STANDARD;
    }
}

void CALL GetKeys(int port, BUTTONS *keys) { keys->Value = sample(port); }
int CALL RomOpen(void) { return sample != 0; }
void CALL RomClosed(void) {}
void CALL ControllerCommand(int port, unsigned char *data) { (void)port; (void)data; }
void CALL ReadController(int port, unsigned char *data) { (void)port; (void)data; }
void CALL SDL_KeyDown(int mod, int key) { (void)mod; (void)key; }
void CALL SDL_KeyUp(int mod, int key) { (void)mod; (void)key; }
