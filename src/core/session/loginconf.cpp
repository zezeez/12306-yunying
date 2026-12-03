#include "core/session/loginconf.h"

LoginConf::LoginConf()
{

}

LoginConf &LoginConf::instance()
{
    static LoginConf lconf;
    return lconf;
}
