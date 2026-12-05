# PlatformIO post-script: `pio run -t ota` builds the firmware, then pushes it
# to the monitor over the network with tools/push_update.py (README
# "Updates"). Set SEN66_HOST if the monitor is not sen66-air-monitor.local.
Import("env")  # noqa: F821 (provided by PlatformIO)

env.AddCustomTarget(  # noqa: F821
    name="ota",
    dependencies="$BUILD_DIR/${PROGNAME}.bin",
    actions=['"$PYTHONEXE" "$PROJECT_DIR/tools/push_update.py" dev "$BUILD_DIR/${PROGNAME}.bin"'],
    title="Push over Wi-Fi",
    description="Build, then install on the monitor over the network",
)
