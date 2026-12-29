#include "Options.h"
#include <cstdio>
#include <cstdlib>

static void check(bool condition, const char* scenario) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", scenario);
        std::exit(1);
    }
}

int main() {
    const auto defaults = parseOptions({});
    check(defaults && !defaults->pinnedPid && !defaults->gdi && !defaults->local && !defaults->retry,
          "foreground defaults");
    check(defaults->elevationArguments() == L"--elevated", "elevation must not pass PID zero");
    const wchar_t* mixed[] = {L"--gdi", L"--pid", L"00042", L"--local"};
    const auto options = parseOptions(mixed);
    check(options && options->gdi && options->local && options->pinnedPid == 42, "combined options");
    check(options->elevationArguments() == L"--elevated --pid 42 --gdi", "elevation keeps PID and GDI");
    const wchar_t* elevated[] = {L"--elevated", L"--pid", L"42", L"--gdi"};
    const auto retry = parseOptions(elevated);
    check(retry && retry->retry && retry->gdi && retry->pinnedPid == 42, "elevated launch");
    check(parsePid(L"4294967295") == MAXDWORD, "DWORD upper bound");
    for (const auto* invalid : {L"", L"0", L"00", L"+1", L"-1", L" 1", L"1 ", L"123abc", L"abc", L"--gdi",
                                L"4294967296", L"9999999999999999999999999999"}) {
        const wchar_t* args[] = {L"--pid", invalid};
        check(!parseOptions(args), "bad PID");
    }
    const wchar_t* missing[] = {L"--pid"};
    const wchar_t* repeated[] = {L"--pid", L"42", L"--pid", L"43"};
    const wchar_t* typo[] = {L"--pdi", L"42"};
    check(!parseOptions(missing) && !parseOptions(repeated) && !parseOptions(typo),
          "missing, repeated or unknown argument");
}
