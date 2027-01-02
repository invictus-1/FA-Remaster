// launcher_pages.h - the launcher's four pages (Play, Parts, What's new, Help). Read by gui.cpp alone, in the middle of
// its drawing code: the setup's own widgets, page changes, install page and failure page serve the launcher too.
// What the pages do is launcher.h's; nothing here touches an install by itself.

const wchar_t kProjectPage[] = L"https://github.com/invictus-1/FA-Remaster";
const wchar_t kProblemPage[] = L"https://github.com/invictus-1/FA-Remaster/issues";
constexpr float kPartRow = 42, kPartTop = 142, kPartBottom = 508;

// The four pages' names at the bottom left, a line under the one that shows.
void LauncherNav(Draw& d) {
    App& a = *d.app;
    const struct { int id; Page page; const wchar_t* name; } tabs[] = {
        {kIdNavPlay, Page::Home, L"Play"}, {kIdNavParts, Page::Parts, L"Parts"}, {kIdNavNews, Page::News, L"What's new"}, {kIdNavHelp, Page::Help, L"Help"}};
    float x = kL - 14;
    for (auto& t : tabs) {
        const float w = d.Width(t.name, F_Button) + 28;
        const bool here = a.page == t.page;
        Button(d, t.id, D2D1::RectF(x, kBtnY, x + w, kBtnY + kBtnH), t.name, Btn::Ghost, !a.running);
        Anim& an = d.A(t.id + 1000);
        an.value = Approach(an.value, here ? 1.f : 0.f, a.dt, 0.07f);
        if (an.value > 0.01f) d.Fill(D2D1::RectF(x + 14, kBtnY + kBtnH - 5, x + 14 + (w - 28) * an.value, kBtnY + kBtnH - 2), 1.5f, C(kAccent));
        x += w + 4;
    }
}

// The big Play button.
void PlayButton(Draw& d, D2D1_RECT_F r, const std::wstring& label, bool enabled) {
    App& a = *d.app;
    Anim& an = d.A(kIdPlay);
    const bool hov = enabled && d.record && a.hover == kIdPlay, prs = hov && a.press == kIdPlay;
    if (!an.init) { an.on = enabled ? 1.f : 0.f; an.init = true; }
    an.hover = Approach(an.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    an.press = Approach(an.press, prs ? 1.f : 0.f, a.dt, 0.025f);
    an.on = Approach(an.on, enabled ? 1.f : 0.f, a.dt, 0.08f);
    if (enabled) d.Hit(kIdPlay, r);
    Look l = ButtonLook(Btn::Primary, an.hover, an.on);
    l.glow = C(kAccent, (0.14f + 0.12f * an.hover) * an.on);
    D2D1_RECT_F q = ButtonBody(d, r, an.hover, an.press, l);
    d.Text(label, q, F_Play, l.text);
}

void PageHome(Draw& d) {
    App& a = *d.app;
    YoungNote(d, D2D1::RectF(kL, 52, kR, 86), L"Still young: you may find some bugs",
                     L"An older PC may show glitches or run slowly. You can report bugs on the Help page.");
    d.Text(L"FA Remastered", D2D1::RectF(kL - 2, 100, 640, 158), F_Title, C(kText));
    if (a.scanned) d.Text(a.here.date.empty() ? L"The installed version could not be read (Help > Check the files)" : L"Version of " + LongDate(a.here.date),
                          D2D1::RectF(kL, 160, 540, 184), F_Body, a.here.date.empty() ? C(kWarn) : C(kText, 0.85f));
    // What the look for a new version found.
    const float sy = 190;
    const bool offer = a.offer.Any();
    std::wstring st = a.list_state == 0 ? L"Looking for a new version..."
                      : a.list_state == 1 ? (offer && a.offer.program ? L"A new version is ready to download" : offer ? L"Newer parts are ready to download"
                                                    : a.list.core.ok ? L"This is the newest version" : L"The list names no version of the program to compare with")
                      : a.list_state == 2 ? L"Could not look for a new version (" + Widen(a.list.brief) + L")"
                                          : L"Not looked for a new version";
    if (a.scanned) {
        if (a.list_state == 0) d.Arc(kL + 8, sy + 10, 6, (float)fmod(a.now * 5.0, 6.2831853), 1.7f, C(kAccent), 1.8f);
        else if (a.list_state == 1 && !offer && a.list.core.ok) d.Tick(kL + 8, sy + 10, 17, 1, C(kAccent), 2);
        else d.Circle(kL + 8, sy + 10, 4, offer ? C(kAccent) : C(kDim));
        d.Text(st, D2D1::RectF(kL + 24, sy, 540, sy + 20), F_Small, C(kGrey));
        if (a.list_state >= 2) {
            const float x = kL + 24 + d.Width(st, F_Small) + 8;
            Button(d, kIdListRetry, D2D1::RectF(x, sy - 4, x + 82, sy + 23), L"Look now", Btn::Ghost);
        }
    }
    if (!a.said.empty()) d.Text(Widen(a.said), D2D1::RectF(kL, 224, 528, 274), F_Small, a.said_bad ? C(kBad) : C(kAccentHi));
    PlayButton(d, D2D1::RectF(kL, 286, kL + 260, 352), a.game ? L"Starting..." : L"Play", a.scanned && !a.game);
    // With FAF's files or without: written into the install at once, for the next start.
    const bool plain = a.args.ask.files == Files::Plain || (a.args.ask.files == Files::Auto && a.faf.plain);
    const bool known = a.scanned && !a.faf_busy, bad = known && !a.faf.AllOk();
    Button(d, kIdWithFaf, D2D1::RectF(kL, 376, kL + 126, 408), L"With FAF", plain ? Btn::Secondary : Btn::Primary, a.scanned && !a.game);
    Button(d, kIdWithoutFaf, D2D1::RectF(kL + 134, 376, kL + 260, 408), L"Without FAF", plain ? Btn::Primary : Btn::Secondary, a.scanned && !a.game);
    if (bad) {
        d.Text(Widen(a.faf.problem), D2D1::RectF(kL, 418, 528, 456), F_Small, C(kBad));
        Button(d, plain ? kIdChooseGame : kIdChooseFaf, D2D1::RectF(kL, 460, kL + 200, 492), plain ? L"Choose the game's folder..." : L"Choose FAF's folder...", Btn::Secondary);
        Button(d, kIdRecheck, D2D1::RectF(kL + 208, 460, kL + 310, 492), L"Check again", Btn::Ghost);
    } else {
        d.Text(plain ? L"The original game, its own AIs and M28AI." : L"FAF's units, balance and mods, with M28AI.",
               D2D1::RectF(kL, 418, 528, 440), F_Small, C(kGrey));
    }
    if (!offer && a.list_state == 1 && !a.offer.fresh.empty()) {
        // A part that came with this version and is not here (an update takes only what was there): its name, and the way to it.
        const D2D1_RECT_F p = D2D1::RectF(560, 376, kR, 492);
        d.Fill(p, 12, C(kPanel, 0.90f));
        d.Stroke(D2D1::RectF(p.left + 0.5f, p.top + 0.5f, p.right - 0.5f, p.bottom - 0.5f), 11.5f, C(kLine), 1);
        d.Text(a.offer.fresh.size() == 1 ? L"NEW PART" : L"NEW PARTS", D2D1::RectF(p.left + 24, p.top + 16, p.right - 24, p.top + 32), F_SmallBold, C(kAccent));
        std::wstring what = std::to_wstring(a.offer.fresh.size()) + L" came with this version";
        for (auto& c : a.choices)
            if (a.offer.fresh.size() == 1 && c.name == a.offer.fresh[0]) what = c.title + L", " + HumanBytesW(a.offer.fresh_download);
        d.Text(what, D2D1::RectF(p.left + 24, p.top + 36, p.right - 24, p.top + 56), F_Small, C(kText));
        Button(d, kIdNewPart, D2D1::RectF(p.left + 24, p.bottom - 46, p.left + 164, p.bottom - 14), L"See the parts", Btn::Secondary);
    }
    if (!offer) return;
    // The new version: what it is, what it brings, one click.
    const D2D1_RECT_F p = D2D1::RectF(560, 100, kR, 492);
    d.Fill(p, 12, C(kPanel, 0.90f));
    d.Stroke(D2D1::RectF(p.left + 0.5f, p.top + 0.5f, p.right - 0.5f, p.bottom - 0.5f), 11.5f, C(kLine), 1);
    const float x = p.left + 20, r = p.right - 20;
    d.Text(a.offer.program ? L"NEW VERSION" : L"NEWER PARTS", D2D1::RectF(x, p.top + 18, r, p.top + 34), F_SmallBold, C(kAccent));
    d.Text(a.offer.program ? LongDate(a.list.core.date) : std::to_wstring(a.offer.parts.size()) + (a.offer.parts.size() == 1 ? L" part" : L" parts"),
           D2D1::RectF(x, p.top + 36, r, p.top + 72), F_Heading, C(kText));
    std::wstring size = L"About " + HumanBytesW(a.offer.download) + L" to download";
    if (a.offer.program && !a.offer.parts.empty()) size += L", " + std::to_wstring(a.offer.parts.size()) + (a.offer.parts.size() == 1 ? L" part" : L" parts") + L" with it";
    d.Text(size, D2D1::RectF(x, p.top + 76, r, p.top + 96), F_Small, C(kGrey));
    const D2D1_RECT_F view = D2D1::RectF(x, p.top + 108, r, p.bottom - 74);
    d.rt->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float y = view.top;
    // (newer parts alone: which ones)
    if (!a.offer.program)
        for (auto& n : a.offer.parts) {
            const int i = a.IndexOf(n);
            const std::wstring t = i < 0 ? Widen(n) : a.choices[i].title;
            const float h = d.Height(t, F_Small, r - x - 14);
            if (y + h > view.bottom) break;
            d.Circle(x + 3, y + 9, 2.2f, C(kAccent, 0.8f));
            d.Text(t, D2D1::RectF(x + 14, y, r, y + h + 4), F_Small, C(kText, 0.88f));
            y += h + 8;
        }
    for (auto& e : a.list.core.news) {
        if (!a.offer.program || (e.date <= a.here.date && y > view.top) || y > view.bottom) break;
        for (auto& l : e.lines) {
            const std::wstring t = Widen(l);
            const float h = d.Height(t, F_Small, r - x - 14);
            // (a whole line or none: the rest is under What's new)
            if (y + h > view.bottom && y > view.top) { y = view.bottom + 1; break; }
            d.Circle(x + 3, y + 9, 2.2f, C(kAccent, 0.8f));
            d.Text(t, D2D1::RectF(x + 14, y, r, y + h + 4), F_Small, C(kText, 0.88f));
            y += h + 8;
        }
    }
    d.rt->PopAxisAlignedClip();
    Button(d, kIdUpdate, D2D1::RectF(x, p.bottom - 58, x + 140, p.bottom - 18), L"Update", Btn::Primary, !a.running && !a.game);
    if (a.offer.program) Button(d, kIdNewsLink, D2D1::RectF(x + 150, p.bottom - 58, x + 260, p.bottom - 18), L"What's new", Btn::Ghost);
}

// The rows of the Parts page: every part but the full textures (a row of their own at the top when the list has them).
std::vector<size_t> PartRows(const App& a) {
    std::vector<size_t> r;
    for (size_t i = 0; i < a.choices.size(); ++i) if (a.choices[i].group != "hd") r.push_back(i);
    return r;
}
// The full textures still to be had: the hd packs whose part is installed here and standard, and what they weigh. A part
// with a newer one waiting comes along first: the full textures of the list belong to that one.
std::vector<std::string> FullTexturesLeft(const App& a, uint64_t& download) {
    std::vector<std::string> n;
    download = 0;
    for (auto& c : a.choices) {
        const int b = c.group == "hd" && c.listed ? a.IndexOf(c.base) : -1;
        if (b < 0 || a.choices[b].state == Choice::New || c.state == Choice::Installed || c.old_hd) continue;
        if (a.choices[b].state == Choice::Update && a.choices[b].listed) {
            n.push_back(a.choices[b].name);
            download += a.choices[b].Fetches(true);
        }
        n.push_back(c.name);
        download += c.download_bytes;
    }
    return n;
}
// What a part to be had weighs, and what comes along with it: the parts it needs that are not here or have a newer one waiting, with
// their full textures where they are full now (Select, as a click on its button chooses them).
std::wstring PartDownload(const App& a, size_t i) {
    const Choice& c = a.choices[i];
    std::wstring s = HumanBytesW(c.download_bytes) + L" to download";
    if (!c.listed || a.list_state != 1) return s;
    uint64_t more = 0;
    for (size_t k : Select(a.choices, c.name, &a.list, SelectOptions()).order) if (k != i) more += a.choices[k].download_bytes;
    return more ? s + L", and " + HumanBytesW(more) + L" it needs" : s;
}
float PartScrollMax(const App& a) {
    const float rows = (float)PartRows(a).size() + (a.HasHd() ? 1 : 0);
    return std::max(0.f, rows * kPartRow - (kPartBottom - kPartTop));
}

void PageParts(Draw& d) {
    App& a = *d.app;
    d.Text(L"Parts", D2D1::RectF(kL, 66, kR, 102), F_Heading, C(kText));
    d.Text(a.list_state == 0   ? L"Reading the list of parts..."
           : a.list_state == 1 ? L"The remastered art comes in parts. The game runs with any of them, and without."
                               : L"The list of parts could not be read: only what is installed here is shown.",
           D2D1::RectF(kL, 106, kR - 100, 128), F_Small, a.list_state >= 2 ? C(kWarn) : C(kGrey));
    if (a.list_state >= 2) Button(d, kIdListRetry, D2D1::RectF(kR - 92, 102, kR, 130), L"Look now", Btn::Ghost);
    const D2D1_RECT_F view = D2D1::RectF(kL, kPartTop, kR + 16, kPartBottom);
    a.part_scroll = std::min(std::max(a.part_scroll, 0.f), PartScrollMax(a));
    Anim& sc = d.A(kIdAnimScroll + 1);
    sc.value = Approach(sc.value, a.part_scroll, a.dt, 0.07f);
    d.rt->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    d.clipping = true;
    d.clip = view;
    float y = kPartTop - sc.value;
    auto row = [&](const std::wstring& name, const std::wstring& tag, const std::wstring& tag2, D2D1_COLOR_F c2, const std::wstring& right, bool there) {
        const D2D1_RECT_F r = D2D1::RectF(kL, y, kR, y + kPartRow - 6);
        const float mid = (r.top + r.bottom) / 2;
        d.Fill(r, 8, C(kPanel, 0.82f));
        if (there) d.Tick(kL + 20, mid, 17, 1, C(kAccent), 2);
        else d.Ring(kL + 20, mid, 6.5f, C(kLine), 1.5f);
        d.Text(name, D2D1::RectF(kL + 40, mid - 11, kL + 400, mid + 11), F_Body, there ? C(kText) : C(kGrey));
        float x = kL + 40 + d.Width(name, F_Body) + 10;
        if (!tag.empty()) x = Tag(d, x, mid, tag, C(kAccent));
        if (!tag2.empty()) Tag(d, x, mid, tag2, c2);
        d.Text(right, D2D1::RectF(kR - 420, mid - 9, kR - 128, mid + 10), F_SmallRight, C(kGrey));
        return D2D1::RectF(kR - 112, r.top + 3, kR - 4, r.bottom - 3);
    };
    const bool can = !a.running && !a.game;
    if (a.HasHd()) {
        uint64_t dl = 0;
        const bool left = !FullTexturesLeft(a, dl).empty();
        bool full = false;
        for (auto& c : a.choices) full = full || c.textures == "full";
        const D2D1_RECT_F b = row(L"Full textures", L"", full && left ? L"some parts" : L"", C(kGrey),
                                  left ? HumanBytesW(dl) + L" to download" : full ? L"installed" : L"for the parts you add", full && !left);
        if (left && a.list_state == 1) Button(d, kIdPartFull, b, L"Add", Btn::Secondary, can);
        y += kPartRow;
    }
    for (size_t i : PartRows(a)) {
        const Choice& c = a.choices[i];
        const int id = kIdPartDo + (int)i;
        const bool there = c.state != Choice::New, newer = c.state == Choice::Update && c.listed;
        if (y < view.bottom && y + kPartRow > view.top) {
            const D2D1_RECT_F b = row(c.title, c.group == "ultra" ? L"Ultra ground" : KindTag(c),
                                      newer ? L"a newer one is here" : c.textures == "full" ? L"full textures" : L"", newer ? C(kWarn) : C(kGrey),
                                      there && !newer ? HumanBytesW(c.installed_bytes) + L" on disk" : PartDownload(a, i), there);
            // (parts of mods share one file: they go only with the whole install, install.cpp)
            if (there && !newer && c.kind == "units-mods") {}
            else if (a.sure == id) Button(d, id, b, L"Really?", Btn::Primary, can);
            else Button(d, id, b, newer ? L"Update" : there ? L"Remove" : L"Add", there && !newer ? Btn::Ghost : Btn::Secondary, can);
        }
        y += kPartRow;
    }
    if (a.choices.empty() && a.list_state != 0) d.Text(L"No parts are installed here.", D2D1::RectF(kL, kPartTop + 6, kR, kPartTop + 30), F_Small, C(kGrey));
    d.clipping = false;
    d.rt->PopAxisAlignedClip();
    if (const float most = PartScrollMax(a); most > 0) {
        const float th = kPartBottom - kPartTop - 6, len = std::max(24.f, th * th / (th + most));
        d.Fill(D2D1::RectF(kR + 8, kPartTop, kR + 12, kPartTop + th), 2, C(kPanel2));
        d.Fill(D2D1::RectF(kR + 8, kPartTop + (th - len) * sc.value / most, kR + 12, kPartTop + (th - len) * sc.value / most + len), 2, C(kAccent, 0.7f));
    }
    if (!a.said.empty()) d.Text(Widen(a.said), D2D1::RectF(kL + 340, kBtnY + 2, kR, kBtnY + 40), F_Small, a.said_bad ? C(kBad) : C(kAccentHi));
}

void PageNews(Draw& d) {
    App& a = *d.app;
    d.Text(L"What's new", D2D1::RectF(kL, 66, kR, 102), F_Heading, C(kText));
    // (the list's when it tells of a newer version, else the installed program's own)
    const std::vector<NewsEntry>& news = a.offer.program && !a.list.core.news.empty() ? a.list.core.news : a.news;
    const D2D1_RECT_F view = D2D1::RectF(kL, 114, kR + 16, kPartBottom);
    if (news.empty()) d.Text(L"There is nothing to show: the installed version's notes could not be read.", D2D1::RectF(kL, 114, kR, 140), F_Body, C(kGrey));
    Anim& sc = d.A(kIdAnimScroll + 2);
    sc.value = Approach(sc.value, a.news_scroll, a.dt, 0.07f);
    d.rt->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float y = view.top - sc.value;
    const float w = kR - kL - 16;
    for (auto& e : news) {
        const bool fresh = !a.here.date.empty() && e.date > a.here.date;
        d.Text(LongDate(e.date), D2D1::RectF(kL, y, kR, y + 22), F_BodyBold, C(kText));
        if (fresh) Tag(d, kL + d.Width(LongDate(e.date), F_BodyBold) + 10, y + 11, L"in the new version", C(kAccent));
        y += 28;
        for (auto& l : e.lines) {
            const std::wstring t = Widen(l);
            float& h = a.news_h[t];
            if (h == 0) h = d.Height(t, F_Small, w);
            if (y < view.bottom && y + h > view.top) {
                d.Circle(kL + 4, y + 9, 2.2f, C(kAccent, 0.8f));
                d.Text(t, D2D1::RectF(kL + 16, y, kL + 16 + w, y + h + 4), F_Small, C(kGrey));
            }
            y += h + 7;
        }
        y += 14;
    }
    d.rt->PopAxisAlignedClip();
    a.news_most = std::max(0.f, y + sc.value - view.top - (view.bottom - view.top));
    a.news_scroll = std::min(std::max(a.news_scroll, 0.f), a.news_most);
    if (a.news_most > 0) {
        const float th = view.bottom - view.top, len = std::max(24.f, th * th / (th + a.news_most)), at = view.top + (th - len) * std::min(1.f, sc.value / a.news_most);
        d.Fill(D2D1::RectF(kR + 8, view.top, kR + 12, view.bottom), 2, C(kPanel2));
        d.Fill(D2D1::RectF(kR + 8, at, kR + 12, at + len), 2, C(kAccent, 0.7f));
    }
}

void PageHelp(Draw& d) {
    App& a = *d.app;
    d.Text(L"Help", D2D1::RectF(kL, 66, kR, 102), F_Heading, C(kText));
    const bool can = a.scanned && !a.running && !a.game;
    float y = 120;
    auto line = [&](int id, const std::wstring& button, const std::wstring& head, const std::wstring& text, bool on, D2D1_COLOR_F c) {
        d.Fill(D2D1::RectF(kL, y, kR, y + 62), 10, C(kPanel, 0.82f));
        d.Text(head, D2D1::RectF(kL + 18, y + 9, kR - 210, y + 30), F_BodyBold, C(kText));
        d.Text(text, D2D1::RectF(kL + 18, y + 31, kR - 200, y + 60), F_Small, c);
        Button(d, id, D2D1::RectF(kR - 184, y + 13, kR - 14, y + 49), button, id == a.sure ? Btn::Primary : Btn::Secondary, on);
        y += 70;
    };
    if (!a.said.empty()) d.Text(Widen(a.said), D2D1::RectF(kL + 90, 72, kR, 108), F_Small, a.said_bad ? C(kBad) : C(kAccentHi));
    const size_t bad = a.damage.Count();
    // (damaged program files of a version that is not offered any more come with the newest one alone)
    const bool newest = !a.damage.program.empty() && a.list_state == 1 && a.list.core.ok && a.list.core.commit != a.here.commit;
    if (!a.damage_known) line(kIdCheckFiles, L"Check the files", L"Something looks wrong?", L"Looks at every file of the game and its parts. It takes a few minutes and changes nothing.", can, C(kGrey));
    else if (!bad) line(kIdCheckFiles, L"Check again", L"Every file is as it was installed", Grouped(a.damage.files) + L" files, " + HumanBytesW(a.damage.bytes) + L" looked at.", can, C(kAccentHi));
    else line(kIdRepair, a.sure == kIdRepair ? L"Really update?" : newest ? (bad == 1 ? L"Update it" : L"Update them") : bad == 1 ? L"Put it right" : L"Put them right", Grouped(bad) + (bad == 1 ? L" file is" : L" files are") + L" not as installed",
              newest ? std::wstring(L"This version is not offered any more: ") + (bad == 1 ? L"it comes" : L"they come") + L" with the version of " + LongDate(a.list.core.date) + L"."
              : a.list_state == 1 ? (bad == 1 ? L"It is downloaded again. Your settings and saved games are not touched." : L"They are downloaded again. Your settings and saved games are not touched.") : L"Putting that right needs a connection: look for a new version first.",
              can && a.list_state == 1, C(kWarn));
    if (a.has_kept) line(kIdGoBack, a.sure == kIdGoBack ? L"Really go back?" : L"Go back", L"The version before: " + LongDate(a.kept.date),
                         a.back_takes.empty() ? std::wstring(L"It was kept by the last update. You can come back to this one the same way.")
                                              : L"It cannot show these new parts, so they are taken away: " + a.back_takes + L".", can, C(kGrey));
    else line(kIdGoBack, L"Go back", L"The version before", a.kept_why.empty() ? L"None is kept. An update keeps the one it replaces, if its files are as they were installed." : Widen(a.kept_why), false, C(kGrey));
    line(kIdProblem, L"Report a problem", L"Found a bug?", L"In the game, Ctrl + F1 makes a report file on your Desktop. Attach it on the project's page.", true, C(kGrey));
    line(kIdProject, L"Open the page", L"The project's page", L"github.com/invictus-1/FA-Remaster. FA Remastered is free; if you paid for it, someone tricked you.", true, C(kGrey));
    d.Text(L"Open your folder of", D2D1::RectF(kL, y + 14, kL + 130, y + 34), F_Small, C(kGrey));
    float x = kL + 134;
    const struct { int id; const wchar_t* name; } folders[] = {{kIdOpenReplays, L"Replays"}, {kIdOpenSaves, L"Saved games"}, {kIdOpenShots, L"Screenshots"}, {kIdOpenSettings, L"Settings"}, {kIdOpenInstall, L"Program"}};
    for (auto& f : folders) {
        const float w = d.Width(f.name, F_Button) + 26;
        Button(d, f.id, D2D1::RectF(x, y + 6, x + w, y + 40), f.name, Btn::Ghost);
        x += w + 2;
    }
    CheckBox(d, kIdLookToggle, kL, y + 56, L"Look for a new version when the launcher opens (downloads only when you say so)", a.look_on);
}
