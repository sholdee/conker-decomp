#pragma once

#include "options.h"
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The rows of CONKER_NEXT_START, "section.key" separated by commas. The launcher names a row there that cannot change
// at once in this session: Sound without the sound helper.
std::set<std::string> nextStartRows(const char *text);

// The menu itself, the same in N64 mode and in RT64 play. It draws into the current ImGui frame. It does not apply or
// save a change, because each play mode does that in its own way.
//
// The menu has five pages: Video, Audio, Controls, Camera and Game. Resume is above them and has the focus when
// the menu opens. Below it is the tab row, one item for the controller and the keys: Up and Down pass it, Left and
// Right on it change the page, and a click selects a tab. LB and RB, or Q and E on the keyboard, change the page from
// anywhere, and the focus then goes to the tab row. Quit is on the Game page.
class Panel {
public:
    // page: the page to show first. The owner keeps page() while the game runs, so the menu opens on its last page.
    // later: the rows that change at the next start in this session only (nextStartRows).
    // looks: a modern control is on, and RT64 play shows every refresh of the display. The two rows of the
    // frame rate keep the player's values and are disabled, and the line below them gives the reason.
    // fastCamera: this session can use Fast camera response. Else its row is disabled, with the reason in its label.
    Panel(std::string title, bool rt64, bool replay, MenuPage page = MenuPage::Video, std::set<std::string> later = {},
          bool looks = false, bool fastCamera = false);
    static void style();
    enum class Action { None, Resume, Quit };
    // fullscreen is the state of the window. It can differ from the saved value. notice is a line at the bottom.
    // refresh is the display rate of RT64 play in Hz, 0 if unknown. The frame rate slider moves over its even rates.
    Action draw(const Options &options, bool fullscreen, const char *notice,
                const std::function<void(const Setting &, int)> &change, unsigned refresh = 0);
    MenuPage page() const { return current; }
    // The text of a row: "(RT64 only)" in N64 mode for an RT64 row, "(play only)" in a replay for a row that a
    // replay disables, "(next start)" for a row that does not change at once.
    // nextStart: the row changes at the next start in this session only.
    static std::string label(const Setting &entry, bool rt64, bool replay = false, bool nextStart = false);
    // Why the row "Fast camera response" is disabled, for its label. The page has no room for one more line. Its
    // conditions count at the start, so after the player turned them on in this session, only the next start is left.
    static std::string fastCameraReason(const Options &options);
    // The text of a row as this panel shows it, in its replay and with the next-start rows of the session.
    std::string rowLabel(const Setting &entry) const { return label(entry, rt64, replay, nextStart(entry)); }
    // The multisample counts of the card in RT64 play, as bits (2 for 2 samples, 4 for 4, 8 for 8). A count without
    // its bit is shown but cannot be chosen. Unknown until set: every count.
    void setSampleCounts(unsigned counts) { sampleCounts = counts; }
    // The supersampling factor that RT64 play last took from the menu, and the one that runs, smaller when
    // the card has too little memory. 0 if unknown.
    // tooLittle: even 1x does not fit the card.
    // pack: the texture pack is the reason.
    void setSupersample(int chosen, int running, bool tooLittle = false, bool pack = false) {
        supersample[0] = chosen, supersample[1] = running, supersample[2] = tooLittle, supersample[3] = pack;
    }
    // The line below the Supersampling row: the running factor when the card gives a smaller one than the row shows
    // (choice 0 to 3 for off to 4x), or that even 1x does not fit, else empty. A new choice that RT64 has not taken
    // yet shows nothing.
    // pack: without the texture pack it would fit, so the line names the pack.
    static std::string supersampleNote(int choice, int chosen, int running, bool tooLittle = false, bool pack = false);

    // The row Resolution of RT64 play: the multiple that Auto gives in the window of the moment, 0 if unknown.
    void setAutoScale(int scale) { autoScale = scale; }
    // The text of a choice of that row with the lines of the picture (292 x 216 on the N64) before supersampling, for
    // example "5x (1080 lines)" or "Auto (7x, 1512 lines)". An unknown scale gives "Auto".
    static constexpr int pictureLines = 216;
    static std::string resolutionText(int choice, int autoScale);

    // The row "Texture pack" of RT64 play, on the Game page, because the Video page is full:
    // the packs that the player has, and the grey line below the row, for example the reason
    // why the chosen pack is not used. Empty: no line. convert: the packs of names that are
    // only there as an .htc file. The launcher converts such a pack when the player chooses it.
    void setPacks(std::vector<std::string> names, std::string note, std::set<std::string> convert = {}) {
        packs = std::move(names), packNote = std::move(note), unconverted = std::move(convert);
    }
    // The pack that the player chose since the last call, empty for None.
    std::optional<std::string> takePack() { return std::exchange(chosenPack, {}); }

private:
    void packRow(const Options &options, const std::function<void(const Setting &, int)> &change);
    void noteInView(bool focused);
    void tabs();
    bool nextStart(const Setting &entry) const { return later.count(std::string(entry.section) + "." + entry.key) != 0; }
    void turn(int step); // to the page before (-1) or after (1), not past the first or the last
    // The bindings of each player, a page of its own with Back below the Controls page: 18 inputs and a
    // dead zone do not fit a window of 648 pixels, so it scrolls.
    enum class Page { Main, Controls };
    void controls(const Options &options, const std::function<void(const Setting &, int)> &change);
    std::string title;
    Page subpage = Page::Main; // the tabbed pages, or the controls of each player
    int player = 0, device = 0; // the page of the controls: the player, and 1 for its keyboard
    bool rt64, replay;
    MenuPage current;
    std::set<std::string> later;
    bool looks, fastCamera;
    bool confirm = false;
    bool focus = true;      // Resume gets the focus.
    bool focusTabs = false; // The tab row gets the focus.
    float noteEnd = 0;      // The end of the note below the row with the focus, 0 without one.
    bool rowFocused = false; // A row had the focus in this picture (noteInView()).
    bool shoulderUp[2] = {false, false}; // LB and RB were seen up since the panel opened.
    unsigned sampleCounts = ~0u;
    int supersample[4] = {0, 0, 0, 0};
    int autoScale = 0;
    std::vector<std::string> packs;
    std::string packNote;
    std::set<std::string> unconverted;
    std::optional<std::string> chosenPack;
};
