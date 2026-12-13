#include <Preferences.h>

#include "node.h"

// Config lives in NVS as one blob plus a version byte, so a firmware with a
// different struct layout starts from defaults instead of reading garbage.
static constexpr uint8_t CONFIG_VERSION = 1;

void config_load(NodeConfig &c)
{
    Preferences p;
    config_defaults(c);
    if (!p.begin("node", true))
        return;
    if (p.getUChar("ver", 0) == CONFIG_VERSION && p.getBytesLength("cfg") == sizeof c)
        p.getBytes("cfg", &c, sizeof c);
    p.end();
}

void config_save(const NodeConfig &c)
{
    Preferences p;
    p.begin("node", false);
    p.putBytes("cfg", &c, sizeof c);
    p.putUChar("ver", CONFIG_VERSION);
    p.end();
}
