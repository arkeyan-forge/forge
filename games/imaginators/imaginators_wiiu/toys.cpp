// A crystal made in the Toy Box has no factory signature: the game would refuse it. It passes the portal library's check as
// signed, as on the Xbox 360 (games/imaginators/imaginators/tag_signature.h); a signature that is there but wrong stays refused.
#include "../imaginators/tag_signature.h"
#include "wiiu/guest.h"
#include <cstdio>

// (message, signed message, its size, public key) -> 0 when the signature is right.
WIIU_ORIGINAL(crypto_sign_ed25519_tweet_open__FPUcPCUcULT2);
WIIU_HOOK(crypto_sign_ed25519_tweet_open__FPUcPCUcULT2)
{
    if (!imaginators::SignatureMissing(static_cast<const uint8_t*>(g_memory.Translate(ctx.r4.u32))))
    {
        WIIU_CALL_ORIGINAL(crypto_sign_ed25519_tweet_open__FPUcPCUcULT2);
        return;
    }
    static bool told = false;
    if (!told)
        fprintf(stderr, "[portal] a toy without its factory signature is taken as signed (virtual)\n");
    told = true;
    wiiu::Return(ctx, 0);
}
