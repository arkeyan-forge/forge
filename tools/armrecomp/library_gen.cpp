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
    static const unsigned char third[] = {
#include "sample_library_3.inc"
    };
    static const unsigned char thumb[] = {
#include "sample_thumb.inc"
    };
    if (argc != 5)
        return 2;
    std::ofstream file(argv[1], std::ios::binary), secondFile(argv[2], std::ios::binary),
        thirdFile(argv[3], std::ios::binary);
    file.write(reinterpret_cast<const char*>(library), sizeof library);
    secondFile.write(reinterpret_cast<const char*>(second), sizeof second);
    thirdFile.write(reinterpret_cast<const char*>(third), sizeof third);
    std::ofstream thumbFile(argv[4], std::ios::binary);
    thumbFile.write(reinterpret_cast<const char*>(thumb), sizeof thumb);
    return thumbFile.flush() && file.flush() && secondFile.flush() && thirdFile.flush() ? 0 : 1;
}
