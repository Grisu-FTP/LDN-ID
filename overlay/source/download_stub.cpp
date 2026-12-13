// libtesla sets these at startup; they normally live in download_funcs.cpp.
#include <cstddef>
namespace ult {
    size_t DOWNLOAD_READ_BUFFER = 0, DOWNLOAD_WRITE_BUFFER = 0, UNZIP_READ_BUFFER = 0, UNZIP_WRITE_BUFFER = 0;
}
