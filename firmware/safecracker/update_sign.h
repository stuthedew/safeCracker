// Switches on the signature check in the Arduino core's Update and
// ArduinoOTA libraries (their UPDATE_SIGN option). tools/build.sh puts this
// file in front of every source file with the compiler's -include option.
//
// The option cannot simply be defined for the whole build. The Nano ESP32
// board files compile a private copy of the Update library for updates over
// USB (variants/arduino_nano_nora/dfu_callbacks.cpp), and that copy does not
// build with the option. Arduino CLI gives the library folders only to the
// sketch and the libraries, so <Update.h> is found there and not while the
// board files compile. A mismatch cannot pass unseen: the sketch calls
// ArduinoOTA.setSignature(), which exists only with the option, so the
// build fails.
#pragma once
#if defined(__cplusplus) && __has_include(<Update.h>)
#define UPDATE_SIGN
#endif
