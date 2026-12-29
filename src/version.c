#include "version.h"

const char *mid_cxx_version_to_str(enum mid_CXXVersion version)
{
    switch (version) {
    case MID_CXX_11:
        return "c++11";
    }
}
