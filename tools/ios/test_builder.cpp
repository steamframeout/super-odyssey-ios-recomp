#include "builder.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
int main(int c, char **v) {
    odb_init(v[1]);
    if (!strcmp(v[2], "gen")) return odb_generate(c - 3, v + 3, v[3]);
    if (!strcmp(v[2], "cc")) {  // many at once, with different -mllvm options
        std::vector<std::thread> t; int bad = 0;
        for (int i = 4; i < c; i++) t.emplace_back([&, i] {
            std::string in = v[i], o = in + ".o", l = in + ".log", inc = std::string("-I") + v[3];
            std::vector<const char*> a = {"clang", i % 3 ? "-O2" : "-O1", "-fno-strict-aliasing", inc.c_str()};
            if (i % 2) a.insert(a.end(), {"-mllvm", "-disable-licm-promotion", "-mllvm", "-join-globalcopies=false", "-fno-slp-vectorize"});
            a.insert(a.end(), {"-DGAMELIB_ID=\"test\"", "-DGAMELIB_MODULES=X(main)", "-c", in.c_str(), "-o", o.c_str()});
            if (odb_clang(a.size(), a.data(), l.c_str())) __sync_fetch_and_add(&bad, 1);
        });
        for (auto &x : t) x.join();
        return bad;
    }
    return odb_link(c - 3, v + 3, v[3]);
}
