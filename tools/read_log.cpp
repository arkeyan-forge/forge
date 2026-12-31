// Reads what a player sent (a log, a report, an issue's comments, in one or several parts) and prints the verdict and
// the summary of each log in it: ArkeyanReadLog <file>... (docs/runtime/host/gamemenu.md, "The verdict")
#include "host/log_received.h"
#include "host/log_text.h"
#include "host/log_verdict.h"
#include <cstdio>
#include <fstream>
#include <iterator>

int main(int argc, char** argv)
{
    std::vector<std::string> texts;
    for (int i = 1; i < argc; i++)
    {
        std::ifstream file(argv[i], std::ios::binary);
        if (!file)
        {
            fprintf(stderr, "cannot read %s\n", argv[i]);
            return 1;
        }
        texts.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    if (texts.empty())
    {
        fprintf(stderr, "usage: ArkeyanReadLog <file>...\n");
        return 2;
    }
    for (const logreceived::Log& log : logreceived::Logs(texts))
        printf("%s\nWhat to do: %s\n\n", logtext::Summary(log.text, log.about).c_str(),
            logtext::Verdicts(log.text, log.about)[0].next.c_str());
    return 0;
}
