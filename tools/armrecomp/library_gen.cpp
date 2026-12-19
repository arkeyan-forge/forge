// Writes sample_library.inc's bytes to the file ArkeyanArmRecomp translates for arm_translate_test.cpp.
#include <fstream>

int main(int argc, char** argv)
{
    static const unsigned char library[] = {
#include "sample_library.inc"
    };
    if (argc != 2)
        return 2;
    std::ofstream file(argv[1], std::ios::binary);
    file.write(reinterpret_cast<const char*>(library), sizeof library);
    return file.flush() ? 0 : 1;
}
