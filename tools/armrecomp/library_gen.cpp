// Writes the invented libraries' bytes to the files ArkeyanArmRecomp translates for arm_translate_test.cpp.
#include <fstream>

int main(int argc, char** argv)
{
    static const unsigned char library[] = {
#include "sample_library.inc"
    };
    static const unsigned char second[] = {
#include "sample_library_2.inc"
    };
    if (argc != 3)
        return 2;
    std::ofstream file(argv[1], std::ios::binary), secondFile(argv[2], std::ios::binary);
    file.write(reinterpret_cast<const char*>(library), sizeof library);
    secondFile.write(reinterpret_cast<const char*>(second), sizeof second);
    return file.flush() && secondFile.flush() ? 0 : 1;
}
