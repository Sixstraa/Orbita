#include <switch.h>
#include <SDL.h>
#include <SDL_ttf.h>
#include <SDL_image.h>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "core.hpp"

#define DIR_CFG "sdmc:/config/orbita"
#define STATE DIR_CFG "/estado.txt"

struct App { std::string path, name, author, version; long size; SDL_Texture* icon; bool tried; };
static SDL_Window* win; static SDL_Renderer* ren;
static TTF_Font* fonts[3]; static float S = 1;
static std::map<std::string, SDL_Texture*> cache;
static State st; static std::vector<App> apps; static std::vector<int> view;
static std::string query, msg, self;
static int sel, section, order;

struct Theme { SDL_Color bg, card, text, dim, accent; };
static const Theme themes[] = {
    {{11,21,25,255},{23,40,46,255},{240,248,246,255},{140,165,165,255},{121,240,186,255}},
    {{0,0,0,255},{20,20,24,255},{255,255,255,255},{150,150,160,255},{255,184,77,255}},
    {{238,242,245,255},{255,255,255,255},{20,30,40,255},{90,105,120,255},{0,110,200,255}}};
#define T themes[st.theme % 3]

static void box(int x, int y, int w, int h, SDL_Color c) {
    SDL_Rect r{int(x*S), int(y*S), int(w*S), int(h*S)};
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a); SDL_RenderFillRect(ren, &r);
}
static void text(const std::string& s, int x, int y, int f, SDL_Color c, int maxW = 1200) {
    if (s.empty()) return;
    std::string key = s + char('0' + f) + std::to_string(c.r << 16 | c.g << 8 | c.b);
    SDL_Texture*& t = cache[key];
    if (!t) {
        SDL_Surface* sf = TTF_RenderUTF8_Blended(fonts[f], s.c_str(), c);
        if (!sf) return;
        t = SDL_CreateTextureFromSurface(ren, sf); SDL_FreeSurface(sf);
    }
    int w, h; SDL_QueryTexture(t, 0, 0, &w, &h);
    int cw = std::min(w, int(maxW*S));
    SDL_Rect src{0, 0, cw, h}, dst{int(x*S), int(y*S), cw, h};
    SDL_RenderCopy(ren, t, &src, &dst);
}
static void clearCache() { for (auto& c : cache) SDL_DestroyTexture(c.second); cache.clear(); }

// 720p en portátil, 1080p en dock, con las fuentes a su tamaño real
static void setMode() {
    float ns = appletGetOperationMode() == AppletOperationMode_Console ? 1.5f : 1.0f;
    if (ns == S && fonts[0]) return;
    S = ns; SDL_SetWindowSize(win, 1280*S, 720*S); clearCache();
    PlFontData fd; plGetSharedFontByType(&fd, PlSharedFontType_Standard);
    int sizes[] = {18, 24, 36};
    for (int i = 0; i < 3; i++) {
        if (fonts[i]) TTF_CloseFont(fonts[i]);
        fonts[i] = TTF_OpenFontRW(SDL_RWFromMem(fd.address, fd.size), 1, sizes[i]*S);
    }
}
static std::string title(const App& a) { auto& p = st.apps[a.path]; return p.alias.empty() ? a.name : p.alias; }

static void refresh() {
    view.clear();
    for (int i = 0; i < (int)apps.size(); i++) {
        Pref& p = st.apps[apps[i].path];
        if (section == 2 ? !p.hidden : p.hidden) continue;
        if (section == 1 && !p.fav) continue;
        if (fold(title(apps[i]) + " " + apps[i].author).find(fold(query)) == std::string::npos) continue;
        view.push_back(i);
    }
    std::stable_sort(view.begin(), view.end(), [](int a, int b) {
        if (order == 1) return st.apps[apps[a].path].used > st.apps[apps[b].path].used;
        if (order == 2) return apps[a].size > apps[b].size;
        return fold(title(apps[a])) < fold(title(apps[b]));
    });
    sel = std::max(0, std::min(sel, (int)view.size() - 1));
}
static void scan(const std::string& dir, int depth) {
    DIR* d = opendir(dir.c_str()); if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name, p = dir + "/" + n;
        if (n[0] == '.') continue;
        if (e->d_type == DT_DIR) { if (depth < 2) scan(p, depth + 1); continue; }
        if (n.size() < 4 || fold(n.substr(n.size() - 4)) != ".nro" || p == self) continue;
        Meta m; if (!readNro(p, m, false)) continue;
        apps.push_back({p, m.name.empty() ? n.substr(0, n.size() - 4) : m.name, m.author, m.version, m.size, nullptr, false});
    }
    closedir(d);
}
static void rescan() {
    for (auto& a : apps) if (a.icon) SDL_DestroyTexture(a.icon);
    apps.clear(); scan("sdmc:/switch", 0); refresh();
}
static bool keyboard(const char* guide, std::string& out) {
    SwkbdConfig k; char buf[64] = {};
    if (R_FAILED(swkbdCreate(&k, 0))) return false;
    swkbdConfigMakePresetDefault(&k); swkbdConfigSetGuideText(&k, guide);
    swkbdConfigSetInitialText(&k, out.c_str()); swkbdConfigSetStringLenMax(&k, 40);
    Result r = swkbdShow(&k, buf, sizeof buf); swkbdClose(&k);
    if (R_SUCCEEDED(r)) out = buf;
    return R_SUCCEEDED(r);
}
static void trashApp(const App& a) {
    std::string base = a.path.substr(a.path.rfind('/') + 1), dst;
    struct stat s; int i = 0;
    do dst = DIR_CFG "/papelera/" + std::to_string(i++) + "_" + base; while (!stat(dst.c_str(), &s));
    if (rename(a.path.c_str(), dst.c_str())) { msg = "No se pudo mover el archivo"; return; }
    st.trash.push_back({dst, a.path}); msg = "Movido a la papelera"; rescan();
}
static void restore() {
    if (st.trash.empty()) { msg = "La papelera está vacía"; return; }
    auto t = st.trash.back(); struct stat s;
    if (!stat(t.second.c_str(), &s) || rename(t.first.c_str(), t.second.c_str())) { msg = "No se pudo restaurar"; return; }
    st.trash.pop_back(); msg = "Restaurado"; rescan();
}

int main(int argc, char** argv) {
    if (argc > 0) self = argv[0];
    plInitialize(PlServiceType_User); psmInitialize();
    SDL_Init(SDL_INIT_VIDEO); TTF_Init(); IMG_Init(IMG_INIT_JPG);
    win = SDL_CreateWindow("Orbita", 0, 0, 1280, 720, 0);
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    std::string user = "Jugador";
    if (R_SUCCEEDED(accountInitialize(AccountServiceType_Application))) {
        AccountUid uid; AccountProfile pr; AccountProfileBase b;
        if (R_SUCCEEDED(accountGetLastOpenedUser(&uid)) && accountUidIsValid(&uid) && R_SUCCEEDED(accountGetProfile(&pr, uid))) {
            if (R_SUCCEEDED(accountProfileGet(&pr, nullptr, &b))) user = cstr(b.nickname, sizeof b.nickname);
            accountProfileClose(&pr);
        }
        accountExit();
    }
    mkdir("sdmc:/config", 0777); mkdir(DIR_CFG, 0777); mkdir(DIR_CFG "/papelera", 0777);
    loadState(STATE, st); setMode(); rescan();
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad; padInitializeDefault(&pad);
    int menu = -1; bool confirm = false, yes = false, run = true;
    const char* items[] = {"Favorito sí/no", "Cambiar nombre", "Ocultar / mostrar", "Mover a papelera", "Restaurar último", "Cambiar tema"};

    while (run && appletMainLoop()) {
        padUpdate(&pad); u64 k = padGetButtonsDown(&pad);
        int tapped = -1; SDL_Event e;
        while (SDL_PollEvent(&e))
            if (e.type == SDL_FINGERDOWN && menu < 0 && !confirm) {
                int x = e.tfinger.x * 1280, y = e.tfinger.y * 720;
                if (x >= 40 && x < 1240 && y >= 150 && y < 630) tapped = (sel / 18) * 18 + (y - 150) / 160 * 6 + (x - 40) / 200;
            }
        bool changed = false; App* cur = view.empty() ? nullptr : &apps[view[sel]];
        if (k) msg.clear();
        if (confirm) {
            if (k & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) yes = !yes;
            if (k & (HidNpadButton_A | HidNpadButton_B)) {
                if ((k & HidNpadButton_A) && yes) { trashApp(*cur); changed = true; }
                confirm = false;
            }
        } else if (menu >= 0) {
            if (k & HidNpadButton_AnyUp) menu = (menu + 5) % 6;
            if (k & HidNpadButton_AnyDown) menu = (menu + 1) % 6;
            if (k & HidNpadButton_B) menu = -1;
            else if (k & HidNpadButton_A) {
                changed = true;
                if (menu == 4) restore();
                else if (menu == 5) st.theme = (st.theme + 1) % 3;
                else if (cur) {
                    Pref& p = st.apps[cur->path];
                    if (menu == 0) p.fav = !p.fav;
                    if (menu == 1) keyboard("Nombre visible (vacío = original)", p.alias);
                    if (menu == 2) p.hidden = !p.hidden;
                    if (menu == 3) { confirm = true; yes = false; }
                }
                menu = -1;
            }
        } else {
            int n = view.size(), old = sel;
            if (k & HidNpadButton_AnyLeft) sel--;
            if (k & HidNpadButton_AnyRight) sel++;
            if (k & HidNpadButton_AnyUp) sel -= 6;
            if (k & HidNpadButton_AnyDown) sel += 6;
            if (k & HidNpadButton_ZL) sel -= 18;
            if (k & HidNpadButton_ZR) sel += 18;
            sel = std::max(0, std::min(sel, n - 1));
            bool open = (k & HidNpadButton_A) && sel == old;
            if (tapped >= 0 && tapped < n) { open = tapped == sel; sel = tapped; }
            if (k & (HidNpadButton_L | HidNpadButton_R)) { section = (section + (k & HidNpadButton_R ? 1 : 2)) % 3; sel = 0; refresh(); }
            if (k & HidNpadButton_Minus) { order = (order + 1) % 3; refresh(); }
            if (k & HidNpadButton_Y) { keyboard("Buscar", query); refresh(); }
            if (k & HidNpadButton_B) { query.clear(); refresh(); }
            if (k & HidNpadButton_X) menu = 0;
            if (k & HidNpadButton_Plus) run = false;
            if (open && !view.empty()) {
                App& a = apps[view[sel]];
                std::string args = "\"" + a.path + "\"";
                if (envHasNextLoad() && R_SUCCEEDED(envSetNextLoad(a.path.c_str(), args.c_str()))) {
                    st.apps[a.path].used = time(nullptr); changed = true; run = false;
                } else msg = "Este entorno no permite abrir otras apps";
            }
        }
        if (changed) { if (!saveState(STATE, st)) msg = "No se pudieron guardar los ajustes"; refresh(); }

        setMode();
        if (cache.size() > 300) clearCache();
        box(0, 0, 1280, 720, T.bg);
        text("ÓRBITA", 40, 24, 2, T.accent);
        u32 bat = 0; char status[96]; time_t now = time(nullptr); char hm[8];
        strftime(hm, sizeof hm, "%H:%M", localtime(&now));
        if (R_SUCCEEDED(psmGetBatteryChargePercentage(&bat))) snprintf(status, sizeof status, "%s   %s   %u%%", user.c_str(), hm, bat);
        else snprintf(status, sizeof status, "%s   %s", user.c_str(), hm);
        text(status, 900, 34, 0, T.text, 340);
        const char* secs[] = {"Todas", "Favoritas", "Ocultas"}; const char* ords[] = {"Nombre", "Recientes", "Tamaño"};
        for (int i = 0; i < 3; i++) text(secs[i], 40 + i * 150, 96, 1, i == section ? T.accent : T.dim);
        text(std::string("Orden: ") + ords[order] + (query.empty() ? "" : "   Búsqueda: " + query), 560, 100, 0, T.dim, 680);
        bool loaded = false;
        for (int i = (sel / 18) * 18, j = 0; i < (int)view.size() && j < 18; i++, j++) {
            App& a = apps[view[i]];
            int x = 40 + j % 6 * 200, y = 150 + j / 6 * 160;
            if (i == sel) box(x + 2, y - 3, 194, 156, T.accent);
            box(x + 5, y, 188, 150, T.card);
            if (!a.tried && !loaded) {   // un icono por fotograma, sin tirones
                a.tried = loaded = true; Meta m;
                if (readNro(a.path, m, true) && !m.icon.empty())
                    a.icon = IMG_LoadTexture_RW(ren, SDL_RWFromConstMem(m.icon.data(), m.icon.size()), 1);
            }
            SDL_Rect r{int((x + 49)*S), int((y + 8)*S), int(100*S), int(100*S)};
            if (a.icon) SDL_RenderCopy(ren, a.icon, 0, &r); else text("NRO", x + 72, y + 40, 1, T.dim);
            text((st.apps[a.path].fav ? "★ " : "") + title(a), x + 13, y + 118, 0, T.text, 172);
        }
        if (view.empty()) text("No hay aplicaciones aquí", 480, 340, 1, T.dim);
        else { App& a = apps[view[sel]];
            text(title(a) + "  ·  " + a.author + "  ·  " + a.version + "  ·  " + std::to_string(a.size / 1024) + " KB", 40, 640, 0, T.text); }
        text(msg.empty() ? "A Abrir   X Opciones   Y Buscar   B Limpiar   L/R Sección   − Orden   + Salir" : msg, 40, 680, 0, msg.empty() ? T.dim : T.accent);
        if (menu >= 0) {
            box(440, 170, 400, 330, T.card);
            for (int i = 0; i < 6; i++) text(items[i], 480, 190 + i * 50, 1, i == menu ? T.accent : T.text);
        }
        if (confirm) {
            box(340, 260, 600, 180, T.card);
            text("¿Mover " + title(apps[view[sel]]) + " a la papelera?", 370, 290, 1, T.text, 540);
            text("Cancelar", 440, 370, 1, yes ? T.dim : T.accent);
            text("Mover", 740, 370, 1, yes ? T.accent : T.dim);
        }
        SDL_RenderPresent(ren);
    }
    clearCache(); IMG_Quit(); TTF_Quit(); SDL_Quit(); psmExit(); plExit();
    return 0;
}
