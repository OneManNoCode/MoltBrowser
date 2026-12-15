// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Public keys trusted to sign MoltBrowser release manifests (see
// release_manifest.h). The matching private key exists only as the
// encrypted GitHub Actions secret UPDATE_SIGNING_KEY, which the release
// workflow on main uses (docs/design/AUTO_RELEASE.md).
//
// Add or rotate a key with:
//   python3 tools/release_signing/molt_release_sign.py add-key <public key>
// which rewrites the block between the markers below. During a rotation keep
// both keys listed for at least one release so every installed version can
// verify the next update. A build with no key here cannot verify updates and
// will not install them automatically (it sends users to the release page).

#include <string_view>

#include "base/containers/span.h"
#include "chrome/browser/molt_ai/update/release_manifest.h"

namespace molt_ai {

namespace {

// Base64 of 32-byte Ed25519 public keys. Empty entries are ignored.
// MOLT_UPDATE_SIGNING_KEYS_BEGIN
constexpr std::string_view kTrustedUpdateSigningKeys[] = {
    "+WCtDmWVa8xeYoIgpVo1cxUq/FZhWaN2rkp73Q49bmI=",  // key id 271b9dc23b0bfb50
};
// MOLT_UPDATE_SIGNING_KEYS_END

}  // namespace

base::span<const std::string_view> TrustedUpdateSigningKeys() {
  return kTrustedUpdateSigningKeys;
}

}  // namespace molt_ai
