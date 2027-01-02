#pragma once
#include "TauriBridge.h"

// GIF Recorder webapp (independent page): the screen is captured and encoded to
// an animated GIF entirely in JS.  Choosing the destination and the window /
// Explorer helpers are the shared file_save / dir_select / app commands; only
// what is specific to this page lives here.
//
// The encoded bytes travel to disk through the existing file_write_binary
// command rather than a new one.
namespace gifrecorder {

// Registers the recorder-specific commands (free-name lookup).
void RegisterGifRecorderHandlers(TauriBridge& bridge);

}  // namespace gifrecorder
