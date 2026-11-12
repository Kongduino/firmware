#!/usr/bin/env python3
# trunk-ignore-all(ruff/F821)
# trunk-ignore-all(flake8/F821): For SConstruct imports

import os

Import("env")


def build_patched(env, node, text):
    """Builds a patched copy of node's source, with the original's directory on the include path."""
    source = node.srcnode().get_abspath()
    name = os.path.basename(source)
    patched_dir = os.path.join(env.subst("$BUILD_DIR"), "k210_patched")
    patched = os.path.join(patched_dir, name)
    os.makedirs(patched_dir, exist_ok=True)
    if not os.path.exists(patched) or open(patched).read() != text:
        with open(patched, "w") as f:
            f.write(text)
    return env.Object(
        os.path.join(patched_dir, os.path.splitext(name)[0] + ".o"),
        patched,
        CPPPATH=list(env["CPPPATH"]) + [os.path.dirname(source)],
    )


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
    return build_patched(env, node, text)


# The Maixduino core receives serial data into a 64-byte ring buffer
# (RING_BUFFER_SIZE, a plain #define): 5.6 ms at 115200 baud, so a protobuf
# frame of the serial API (up to ~500 bytes, an XModem chunk is ~170) overflows
# it whenever the main loop is busy for longer. UARTClass keeps the buffer
# behind a pointer (RingBuffer *_buff) and only UARTClass.cpp touches it, so
# that file is built from a copy that allocates a 4 KB buffer and casts the
# pointer at each use; the class layout is the same everywhere.
SERIAL_RX_BUFFER = 4096


def uart_big_rx_buffer(env, node):
    source = node.srcnode().get_abspath()
    with open(source) as f:
        text = f.read()
    if text.count("new RingBuffer()") != 2 or "_buff->" not in text:
        print("k210_extra.py: UARTClass.cpp isn't as expected, building it unchanged")
        return node
    prefix = (
        "// K210 (k210_extra.py): a %d-byte receive buffer instead of the core's RING_BUFFER_SIZE\n"
        "typedef RingBufferN<%d> K210RingBuffer;\n"
        "#define K210_RX(buff) reinterpret_cast<K210RingBuffer *>(buff)\n"
    ) % (SERIAL_RX_BUFFER, SERIAL_RX_BUFFER)
    text = text.replace("new RingBuffer()", "reinterpret_cast<RingBuffer *>(new K210RingBuffer())")
    text = text.replace("delete this->_buff;", "delete K210_RX(this->_buff);")
    text = text.replace("delete _buff;", "delete K210_RX(_buff);")
    text = text.replace("this->_buff->", "K210_RX(this->_buff)->")
    text = text.replace("driver._buff->", "K210_RX(driver._buff)->")
    # The prefix needs RingBufferN, from UARTClass.h's includes: after the first include
    marker = '#include "UARTClass.h"\n'
    if marker not in text:
        print("k210_extra.py: no UARTClass.h include in UARTClass.cpp, building it unchanged")
        return node
    text = text.replace(marker, marker + prefix, 1)
    return build_patched(env, node, text)


env.AddBuildMiddleware(busio_keep_bus, "*Adafruit_I2CDevice.cpp")
env.AddBuildMiddleware(uart_big_rx_buffer, "*cores/arduino/UARTClass.cpp")
