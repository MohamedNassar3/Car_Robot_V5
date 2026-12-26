# Added for this project (not part of ESP-DL). PlatformIO puts the Arduino core's include folders ahead of a
# library's own -I flags, and the core carries an older copy of ESP-DL's headers. Drop that copy here, so this
# library compiles only against the headers of its own source. Projects using the library get these folders first.
Import("env")  # noqa: F821

before = list(env.get("CPPPATH", []))  # noqa: F821
env.Replace(CPPPATH=[p for p in before if "espressif__esp-dl" not in str(p).replace("\\", "/")])  # noqa: F821
