#!/usr/bin/env python3
# trunk-ignore-all(ruff/F821)
# trunk-ignore-all(flake8/F821): For SConstruct imports

import os

Import("env")


# Adafruit BusIO starts the I2C bus itself (Wire.begin(), no arguments), and
# stops it in end(). Maixduino's TwoWire::begin() then routes the controller to
# its default pins (the Amigo's main bus, IO27/IO24), wherever main.cpp put
# it, and has no end(). Meshtastic begins both buses with their pins, so
# Adafruit_I2CDevice.cpp is built from a copy without those two calls.
def busio_keep_bus(env, node):
    source = node.srcnode().get_abspath()
    with open(source) as f:
        text = f.read()
    for call in ("_wire->begin();", "_wire->end();"):
        if call not in text:
            print("k210_extra.py: %s not found in %s, building it unchanged" % (call, source))
            return node
        text = text.replace(call, "// %s left out on K210 (k210_extra.py)" % call)

    patched_dir = os.path.join(env.subst("$BUILD_DIR"), "k210_patched")
    patched = os.path.join(patched_dir, os.path.basename(source))
    os.makedirs(patched_dir, exist_ok=True)
    if not os.path.exists(patched) or open(patched).read() != text:
        with open(patched, "w") as f:
            f.write(text)
    return env.Object(
        os.path.join(patched_dir, "Adafruit_I2CDevice.o"),
        patched,
        CPPPATH=list(env["CPPPATH"]) + [os.path.dirname(source)],
    )


env.AddBuildMiddleware(busio_keep_bus, "*Adafruit_I2CDevice.cpp")
