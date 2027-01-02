#pragma once
// ---------------------------------------------------------------------------
// mmf_build.h - build one EVCM1 generation straight from a volume's MFT.
//
// One MFT pass: the record array is sized from the file system's MFT slot count
// (FSCTL_GET_NTFS_VOLUME_DATA), which is an upper bound of what a scan returns, and the
// name arena grows while scanning (Store::growNames). The generation is written to
// `<outPath>.building` and published with a single rename, so a reader never sees a
// half-built or still-growing file.
// ---------------------------------------------------------------------------
#include <string>

namespace pti {
namespace mmf {

// Writes one generation for `device` (like L"\\\\.\\C:") to `outPath`, replacing
// any existing file. Requires administrator (raw volume access).
// Returns 0 on success.
// Builds one generation for `device` into `outPath`. With publish == false the result stays in
// `<outPath>.building` and publishGeneration() renames it later (the service does that for all
// volumes at once, so a client never maps a half set of files).
int  buildGeneration(const std::wstring& device, const std::wstring& outPath, bool publish = true);
bool publishGeneration(const std::wstring& outPath, std::string& err);

} // namespace mmf
} // namespace pti
