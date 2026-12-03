#include "core/config/secret_codec.h"

namespace core
{

namespace
{

const SecretCodec *g_secretCodec = nullptr;

} // namespace

void setSecretCodec(const SecretCodec *codec)
{
    g_secretCodec = codec;
}

const SecretCodec *secretCodec()
{
    return g_secretCodec;
}

} // namespace core
