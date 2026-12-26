#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <map>
#include <fstream>
#include <sstream>

struct Meta { std::string name, author, version; std::vector<uint8_t> icon; long size = 0; };

inline bool readAt(FILE* f, long off, void* p, size_t n) {
    return off >= 0 && !fseek(f, off, SEEK_SET) && fread(p, 1, n, f) == n;
}
inline std::string cstr(const char* p, size_t n) { size_t l = 0; while (l < n && p[l]) l++; return {p, l}; }

// Valida el NRO y lee nombre, autor, versión e icono sin fiarse de los offsets.
inline bool readNro(const std::string& path, Meta& m, bool wantIcon) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[4]; uint32_t size = 0; uint64_t h[7] = {};
    fseek(f, 0, SEEK_END); m.size = ftell(f);
    bool ok = readAt(f, 0x10, magic, 4) && std::string(magic, 4) == "NRO0"
           && readAt(f, 0x18, &size, 4) && size <= (uint64_t)m.size;
    if (ok && readAt(f, size, h, sizeof h) && (uint32_t)h[0] == 0x54455341 /* ASET */) {
        uint64_t iconOff = h[1], iconLen = h[2], nacpOff = h[3], nacpLen = h[4];
        auto fits = [&](uint64_t o, uint64_t l) { uint64_t room = m.size - size; return o <= room && l <= room - o; };
        if (nacpLen >= 0x4000 && fits(nacpOff, nacpLen)) {
            std::vector<char> n(0x4000);
            if (readAt(f, size + nacpOff, n.data(), n.size())) {
                for (int i = 0; i < 16 && m.name.empty(); i++) {
                    m.name = cstr(&n[i * 0x300], 0x200);
                    m.author = cstr(&n[i * 0x300 + 0x200], 0x100);
                }
                m.version = cstr(&n[0x3060], 0x10);
            }
        }
        if (wantIcon && iconLen && iconLen <= 0x100000 && fits(iconOff, iconLen)) {
            m.icon.resize(iconLen);
            if (!readAt(f, size + iconOff, m.icon.data(), iconLen)) m.icon.clear();
        }
    }
    fclose(f);
    return ok;
}

// minúsculas y sin acentos, para buscar "musica" y encontrar "Música"
inline std::string fold(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = s[i];
        if (c == 0xC3 && i + 1 < s.size()) {
            unsigned char d = (unsigned char)s[++i] | 0x20;
            o += d >= 0xA0 && d <= 0xA5 ? 'a' : d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xAC && d <= 0xAF ? 'i'
               : d >= 0xB2 && d <= 0xB6 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : d == 0xB1 ? 'n' : '?';
        } else o += (c >= 'A' && c <= 'Z') ? c + 32 : c;
    }
    return o;
}

struct Pref { bool fav = false, hidden = false; long used = 0; std::string alias; };
struct State { int theme = 0; std::map<std::string, Pref> apps; std::vector<std::pair<std::string, std::string>> trash; };

inline bool loadFile(const std::string& file, State& s) {
    std::ifstream in(file); std::string line;
    if (!std::getline(in, line) || line != "ORBITA1") return false;
    State r; bool complete = false;
    while (std::getline(in, line)) {
        std::vector<std::string> v; std::stringstream ss(line); std::string x;
        while (std::getline(ss, x, '\t')) v.push_back(x);
        if (v.empty()) continue;
        if (v[0] == "E") complete = true;
        else if (v[0] == "M" && v.size() == 2) r.theme = atoi(v[1].c_str());
        else if (v[0] == "T" && v.size() == 3) r.trash.push_back({v[1], v[2]});
        else if (v[0] == "A" && v.size() >= 5)
            r.apps[v[1]] = {v[2] == "1", v[3] == "1", atol(v[4].c_str()), v.size() > 5 ? v[5] : ""};
    }
    if (complete) s = r;
    return complete;
}
inline void loadState(const std::string& f, State& s) { if (!loadFile(f, s)) loadFile(f + ".bak", s); }

// Escritura en temporal y renombrado: un apagado a medias deja la copia anterior.
inline bool saveState(const std::string& f, const State& s) {
    std::ofstream o(f + ".tmp");
    o << "ORBITA1\nM\t" << s.theme << '\n';
    for (auto& a : s.apps)
        o << "A\t" << a.first << '\t' << a.second.fav << '\t' << a.second.hidden << '\t' << a.second.used << '\t' << a.second.alias << '\n';
    for (auto& t : s.trash) o << "T\t" << t.first << '\t' << t.second << '\n';
    o << "E\n"; o.close();
    if (!o) return false;
    State old;
    if (loadFile(f, old)) { remove((f + ".bak").c_str()); rename(f.c_str(), (f + ".bak").c_str()); }
    else remove(f.c_str());
    return !rename((f + ".tmp").c_str(), f.c_str());
}
