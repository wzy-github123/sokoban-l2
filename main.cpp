// SPDX-License-Identifier: Apache-2.0
// Sokoban L2 — push-box puzzle with level select, undo, demo, sprites.
#include <cstdint>

#include "sdk/micropixel.hpp"
#include "sokoban-l2_assets.hpp"

namespace {

using micropixel::Point;
using micropixel::Rect;

// Layout: top info (y=4), board (y=18..212), bottom buttons (y=218..232)
constexpr int32_t kBoardLeft = 8;
constexpr int32_t kBoardTop = 18;
constexpr int32_t kBoardRight = 312;
constexpr int32_t kBoardBottom = 212;
// Bottom button bar
constexpr int32_t kBtnY = 218;
constexpr int32_t kMaxW = 12;
constexpr int32_t kMaxH = 9;
constexpr int32_t kMaxBoxes = 6;
constexpr int32_t kHistoryMax = 512;
constexpr int32_t kSwipeTrigger = 18;
// Menu layout
// Level select: one column of 6 per page, swipe left/right to change page
constexpr int32_t kMenuPerPage = 6;   // levels shown per page (vertical column)
constexpr int32_t kMenuTile = 30;
constexpr int32_t kMenuGap = 6;
constexpr int32_t kMenuX0 = 130;      // column x position (centered)
constexpr int32_t kMenuY0 = 30;

#include "levels.inc"

// ---- state ----------------------------------------------------------------
char g_grid[kMaxH][kMaxW + 1];
int32_t g_w = 0, g_h = 0;
Point g_boxes[kMaxBoxes];
int32_t g_box_count = 0;
Point g_player{0, 0};

struct Move { Point player; int32_t box; Point box_from; };
Move g_history[kHistoryMax];
int32_t g_history_len = 0;

int32_t g_level = 0;
int32_t g_moves = 0, g_pushes = 0;
bool g_solved = false;
uint32_t g_solved_mask = 0;
int32_t g_menu_page = 0;  // current page in level select

enum class Mode : uint8_t { kGame, kMenu, kDemo };
Mode g_mode = Mode::kGame;

bool g_audio_ok = false;

// Sprites (pointers to stack-living Textures in main; globals with
// non-trivial destructors trigger __cxa_atexit in the -nostdlib WASM link)
micropixel::Texture* g_tex_wall = nullptr;
micropixel::Texture* g_tex_crate = nullptr;
micropixel::Texture* g_tex_crate_on = nullptr;
micropixel::Texture* g_tex_player = nullptr;
micropixel::Texture* g_tex_ground = nullptr;
micropixel::Texture* g_tex_goal = nullptr;
micropixel::Texture* g_tex_background = nullptr;
bool g_sprites_ok = false;

bool Same(Point a, Point b) { return a.x == b.x && a.y == b.y; }
bool IsWall(int32_t x, int32_t y) { return x < 0 || y < 0 || x >= g_w || y >= g_h || g_grid[y][x] == '#'; }
bool IsGoal(int32_t x, int32_t y) { return g_grid[y][x] == '.'; }
int32_t BoxAt(Point p) { for (int32_t i = 0; i < g_box_count; ++i) if (Same(g_boxes[i], p)) return i; return -1; }
bool LevelComplete() { for (int32_t i = 0; i < g_box_count; ++i) if (!IsGoal(g_boxes[i].x, g_boxes[i].y)) return false; return true; }

void MarkSolved() {
    g_solved_mask |= (1U << g_level);
}

bool IsLevelSolved(int32_t idx) { return (g_solved_mask & (1U << idx)) != 0; }
bool IsLevelUnlocked(int32_t idx) { return idx == 0 || IsLevelSolved(idx - 1); }

void LoadLevel(int32_t index) {
    for (int32_t i = 0; i < kMaxH; ++i) for (int32_t j = 0; j <= kMaxW; ++j) g_grid[i][j] = ' ';
    g_box_count = 0; g_history_len = 0; g_moves = 0; g_pushes = 0; g_solved = false;
    if (index < 0 || index >= kLevelCount) index = 0;
    const int32_t offset = kLevelIndex[index].offset;
    const int32_t height = kLevelIndex[index].height;
    g_w = 0;
    for (int32_t row = 0; row < height && row < kMaxH; ++row) {
        const char* s = kLevelRows[offset + row];
        int32_t len = 0;
        while (s[len] != '\0' && len < kMaxW) {
            const char c = s[len];
            if (c == '#') g_grid[row][len] = '#';
            else if (c == '.') g_grid[row][len] = '.';
            else if (c == '$') g_boxes[g_box_count++] = Point{len, row};
            else if (c == '*') { g_grid[row][len] = '.'; g_boxes[g_box_count++] = Point{len, row}; }
            else if (c == '@') g_player = Point{len, row};
            else if (c == '+') { g_grid[row][len] = '.'; g_player = Point{len, row}; }
            else g_grid[row][len] = ' ';
            ++len;
        }
        if (len > g_w) g_w = len;
    }
    g_h = height;
}

int32_t g_cell = 16;
int32_t g_origin_x = 0, g_origin_y = 0;

void ComputeGeometry() {
    int32_t cell = (kBoardRight - kBoardLeft) / (g_w > 0 ? g_w : 1);
    const int32_t cell_h = (kBoardBottom - kBoardTop) / (g_h > 0 ? g_h : 1);
    if (cell_h < cell) cell = cell_h;
    if (cell < 6) cell = 6;
    if (cell > 24) cell = 24;
    g_cell = cell;
    g_origin_x = kBoardLeft + ((kBoardRight - kBoardLeft) - cell * g_w) / 2;
    g_origin_y = kBoardTop + ((kBoardBottom - kBoardTop) - cell * g_h) / 2;
}

Rect CellRect(Point p, int32_t inset) {
    return Rect{g_origin_x + p.x * g_cell + inset, g_origin_y + p.y * g_cell + inset, g_cell - 2 * inset, g_cell - 2 * inset};
}

void PlayTone(micropixel::Audio& audio, uint32_t hz, uint32_t ms, uint16_t vol) {
    if (!g_audio_ok) return;
    micropixel::Tone tone{};
    tone.frequency_hz = hz;
    tone.duration = micropixel::Duration::Milliseconds(ms);
    tone.volume_per_mille = vol;
    (void)audio.Play(tone);
}

bool TryMove(int32_t dx, int32_t dy, micropixel::Audio& audio) {
    if (g_solved) return false;
    const Point next{g_player.x + dx, g_player.y + dy};
    if (IsWall(next.x, next.y)) return false;
    const int32_t box = BoxAt(next);
    if (box >= 0) {
        const Point beyond{next.x + dx, next.y + dy};
        if (IsWall(beyond.x, beyond.y) || BoxAt(beyond) >= 0) return false;
        Move record{g_player, box, g_boxes[box]};
        if (g_history_len < kHistoryMax) g_history[g_history_len++] = record;
        g_boxes[box] = beyond; g_player = next; ++g_moves; ++g_pushes;
        PlayTone(audio, IsGoal(beyond.x, beyond.y) ? 1046U : 300U, 40U, 50U);
        if (LevelComplete()) {
            g_solved = true; MarkSolved();
            PlayTone(audio, 1318U, 240U, 70U);
        }
        return true;
    }
    Move record{g_player, -1, Point{0, 0}};
    if (g_history_len < kHistoryMax) g_history[g_history_len++] = record;
    g_player = next; ++g_moves;
    PlayTone(audio, 500U, 18U, 25U);
    return true;
}

void Undo() {
    if (g_history_len == 0 || g_solved) return;
    const Move& r = g_history[--g_history_len];
    if (r.box >= 0) { g_boxes[r.box] = r.box_from; --g_pushes; }
    g_player = r.player; --g_moves;
}

char* AppendInt(char* cursor, int32_t value) {
    char digits[12]; int32_t count = 0;
    uint32_t v = value < 0 ? 0U : static_cast<uint32_t>(value);
    if (v == 0) digits[count++] = '0';
    while (v > 0) { digits[count++] = static_cast<char>('0' + v % 10U); v /= 10U; }
    while (count > 0) *cursor++ = digits[--count];
    return cursor;
}
char* AppendText(char* cursor, const char* t) { while (*t) *cursor++ = *t++; return cursor; }

// ---- rendering ------------------------------------------------------------
void RenderGame(micropixel::Renderer& renderer) {
    micropixel::Scene scene = renderer.CreateScene(micropixel::Color::Black()).value();

    // Top info bar: single compact line
    char hud[80];
    { char* c = hud;
      c = AppendText(c, "LV"); c = AppendInt(c, g_level + 1);
      c = AppendText(c, "/"); c = AppendInt(c, kLevelCount);
      c = AppendText(c, "  M"); c = AppendInt(c, g_moves);
      c = AppendText(c, "  P"); c = AppendInt(c, g_pushes);
      *c = '\0'; }
    (void)scene.CreateLabel({8, 4}, hud, micropixel::Color::Rgb(180, 190, 200)).value();

    if (g_sprites_ok && g_tex_wall != nullptr) {
        // Full-screen background texture (dark brick wall, drawn first)
        if (g_tex_background != nullptr) {
            (void)scene.CreateSprite(*g_tex_background, Rect{0, 0, 320, 240}, Rect{0, 0, 320, 240}).value();
        }

        for (int32_t y = 0; y < g_h; ++y) {
            for (int32_t x = 0; x < g_w; ++x) {
                Point cell{x, y};
                Rect r = CellRect(cell, 0);
                if (g_grid[y][x] == '#') {
                    (void)scene.CreateSprite(*g_tex_wall, r, Rect{0, 0, 64, 64}).value();
                } else {
                    (void)scene.CreateSprite(*g_tex_ground, r, Rect{0, 0, 64, 64}).value();
                    if (g_grid[y][x] == '.') {
                        (void)scene.CreateSprite(*g_tex_goal, r, Rect{0, 0, 64, 64}).value();
                    }
                }
            }
        }
        for (int32_t i = 0; i < g_box_count; ++i) {
            Rect r = CellRect(g_boxes[i], 0);
            const bool on_goal = IsGoal(g_boxes[i].x, g_boxes[i].y);
            // Swap to a distinct crate sprite when the box sits on its goal
            if (on_goal && g_tex_crate_on != nullptr) {
                (void)scene.CreateSprite(*g_tex_crate_on, r, Rect{0, 0, 64, 64}).value();
            } else {
                (void)scene.CreateSprite(*g_tex_crate, r, Rect{0, 0, 64, 64}).value();
            }
        }
        (void)scene.CreateSprite(*g_tex_player, CellRect(g_player, 0), Rect{0, 0, 64, 64}).value();
    } else {
        // Shape-based fallback
        for (int32_t y = 0; y < g_h; ++y) {
            for (int32_t x = 0; x < g_w; ++x) {
                Point cell{x, y};
                if (g_grid[y][x] == '#') {
                    (void)scene.CreateShape(CellRect(cell, 0), micropixel::Color::Rgb(70, 82, 96)).value();
                } else if (g_grid[y][x] == '.') {
                    (void)scene.CreateShape(CellRect(cell, 0), micropixel::Color::Rgb(16, 20, 26)).value();
                    (void)scene.CreateShape(CellRect(cell, g_cell * 3 / 8), micropixel::Color::Rgb(220, 200, 90)).value();
                } else {
                    (void)scene.CreateShape(CellRect(cell, 0), micropixel::Color::Rgb(16, 20, 26)).value();
                }
            }
        }
        for (int32_t i = 0; i < g_box_count; ++i) {
            const bool done = IsGoal(g_boxes[i].x, g_boxes[i].y);
            const auto crate = done ? micropixel::Color::Rgb(96, 200, 120) : micropixel::Color::Rgb(178, 122, 74);
            (void)scene.CreateShape(CellRect(g_boxes[i], 1), crate).value();
        }
        (void)scene.CreateShape(CellRect(g_player, 1), micropixel::Color::Rgb(120, 220, 255)).value();
    }

    // Bottom button bar: three small buttons, evenly spaced
    const micropixel::Color btn_color = micropixel::Color::Rgb(90, 110, 140);
    (void)scene.CreateLabel({24, kBtnY}, "UNDO", btn_color).value();
    (void)scene.CreateLabel({140, kBtnY}, "DEMO", micropixel::Color::Rgb(180, 150, 90)).value();
    (void)scene.CreateLabel({252, kBtnY}, "LIST", btn_color).value();
    // Thin separator line above buttons
    (void)scene.CreateShape(Rect{0, kBtnY - 4, 320, 1}, micropixel::Color::Rgb(40, 45, 52)).value();

    if (g_solved) {
        char banner[56]; char* c = banner;
        c = AppendText(c, "SOLVED! M"); c = AppendInt(c, g_moves);
        if (g_level + 1 < kLevelCount) c = AppendText(c, " - TAP NEXT");
        else c = AppendText(c, " - ALL DONE!");
        *c = '\0';
        (void)scene.CreateLabel({64, 110}, banner, micropixel::Color::Rgb(120, 255, 160)).value();
    }
    if (g_mode == Mode::kDemo) {
        (void)scene.CreateLabel({64, 100}, "DEMO - tap=step, swipe=exit", micropixel::Color::Rgb(255, 200, 80)).value();
    }

    renderer.Present(scene).value();
}

void RenderMenu(micropixel::Renderer& renderer) {
    micropixel::Scene scene = renderer.CreateScene(micropixel::Color::Black()).value();

    const int32_t total_pages = (kLevelCount + kMenuPerPage - 1) / kMenuPerPage;
    if (g_menu_page >= total_pages) g_menu_page = total_pages - 1;
    if (g_menu_page < 0) g_menu_page = 0;

    char title[40]; char* c = title;
    c = AppendText(c, "LEVELS ");
    c = AppendInt(c, g_menu_page * kMenuPerPage + 1);
    c = AppendText(c, "-");
    c = AppendInt(c, (g_menu_page + 1) * kMenuPerPage < kLevelCount ? (g_menu_page + 1) * kMenuPerPage : kLevelCount);
    c = AppendText(c, "  (< > swipe)  ");
    c = AppendInt(c, g_menu_page + 1);
    c = AppendText(c, "/");
    c = AppendInt(c, total_pages);
    *c = '\0';
    (void)scene.CreateLabel({4, 4}, title, micropixel::Color::White()).value();

    // Show 6 levels vertically in the center, with page arrows on the sides
    const int32_t base_idx = g_menu_page * kMenuPerPage;
    for (int32_t row = 0; row < kMenuPerPage; ++row) {
        const int32_t idx = base_idx + row;
        if (idx >= kLevelCount) break;

        const int32_t y = kMenuY0 + row * (kMenuTile + kMenuGap);
        const Rect tile{kMenuX0, y, kMenuTile + 60, kMenuTile};  // wider tiles for readability

        const bool unlocked = IsLevelUnlocked(idx);
        const bool solved = IsLevelSolved(idx);
        const bool current = idx == g_level;

        micropixel::Color bg = micropixel::Color::Rgb(30, 36, 44);
        micropixel::Color fg = micropixel::Color::Rgb(120, 130, 140);
        if (solved) { bg = micropixel::Color::Rgb(20, 80, 40); fg = micropixel::Color::Rgb(100, 255, 140); }
        if (current) { bg = micropixel::Color::Rgb(30, 60, 100); fg = micropixel::Color::Rgb(120, 200, 255); }
        if (!unlocked) { bg = micropixel::Color::Rgb(16, 18, 22); fg = micropixel::Color::Rgb(50, 55, 60); }

        (void)scene.CreateShape(tile, bg).value();

        char label[8]; char* lc = label;
        lc = AppendInt(lc, idx + 1);
        *lc = '\0';
        (void)scene.CreateLabel({kMenuX0 + 8, y + kMenuTile / 2 - 8}, label, fg).value();

        if (solved) {
            (void)scene.CreateLabel({kMenuX0 + 50, y + kMenuTile / 2 - 8}, "V", micropixel::Color::Rgb(100, 255, 140)).value();
        }
        if (current) {
            (void)scene.CreateLabel({kMenuX0 + 62, y + kMenuTile / 2 - 8}, "<", micropixel::Color::Rgb(120, 200, 255)).value();
        }
    }

    // Page navigation arrows
    if (g_menu_page > 0) {
        (void)scene.CreateLabel({20, 120}, "< PREV", micropixel::Color::Rgb(100, 160, 220)).value();
    }
    if (g_menu_page < total_pages - 1) {
        (void)scene.CreateLabel({250, 120}, "NEXT >", micropixel::Color::Rgb(100, 160, 220)).value();
    }

    renderer.Present(scene).value();
}

void Render(micropixel::Renderer& renderer) {
    if (g_mode == Mode::kMenu) RenderMenu(renderer);
    else RenderGame(renderer);
}

// ---- demo playback (precomputed solutions, zero device compute) -----------
int32_t g_demo_step = 0;

void StartDemo(int32_t level_idx) {
    LoadLevel(level_idx);
    ComputeGeometry();
    g_demo_step = 0;
    g_mode = Mode::kDemo;
}

void DemoStep(micropixel::Audio& audio) {
    const char* sol = kSolutions[g_level];
    if (sol == nullptr || sol[0] == '\0' || g_demo_step >= 256) {
        g_mode = Mode::kGame;
        return;
    }
    const char c = sol[g_demo_step];
    if (c == '\0') {
        g_mode = Mode::kGame;
        return;
    }
    ++g_demo_step;
    int32_t dx = 0, dy = 0;
    switch (c) {
        case 'L': dx = -1; break;
        case 'R': dx = 1; break;
        case 'U': dy = -1; break;
        case 'D': dy = 1; break;
    }
    (void)TryMove(dx, dy, audio);
}

}  // namespace

int main() {
    micropixel::Application app;
    micropixel::Renderer renderer = app.renderer();
    micropixel::Audio audio = app.audio();
    g_audio_ok = audio.info().has_value();
    micropixel::KVStore storage = app.storage();
    g_solved_mask = storage.GetU32Or("solved_mask", 0U);

    // Load sprites (from Kenney Sokoban Pack, CC0).
    // Textures live on main's stack; globals point at them (see comment
    // at the pointer declarations for why).
    micropixel::Texture tex_wall{}, tex_crate{}, tex_crate_on{}, tex_player{}, tex_ground{}, tex_goal{}, tex_bg{};
    {
        auto wall = app.resources().LoadTexture(sokoban_l2_assets::wall);
        auto crate = app.resources().LoadTexture(sokoban_l2_assets::crate);
        auto crate_on = app.resources().LoadTexture(sokoban_l2_assets::crate_on);
        auto player = app.resources().LoadTexture(sokoban_l2_assets::player);
        auto ground = app.resources().LoadTexture(sokoban_l2_assets::ground);
        auto goal = app.resources().LoadTexture(sokoban_l2_assets::goal);
        auto bg = app.resources().LoadTexture(sokoban_l2_assets::background);
        if (wall.has_value() && crate.has_value() && player.has_value() && ground.has_value() && goal.has_value()) {
            tex_wall = static_cast<micropixel::Texture&&>(wall.value());
            tex_crate = static_cast<micropixel::Texture&&>(crate.value());
            tex_player = static_cast<micropixel::Texture&&>(player.value());
            tex_ground = static_cast<micropixel::Texture&&>(ground.value());
            tex_goal = static_cast<micropixel::Texture&&>(goal.value());
            g_tex_wall = &tex_wall; g_tex_crate = &tex_crate; g_tex_player = &tex_player;
            g_tex_ground = &tex_ground; g_tex_goal = &tex_goal;
            if (crate_on.has_value()) {
                tex_crate_on = static_cast<micropixel::Texture&&>(crate_on.value());
                g_tex_crate_on = &tex_crate_on;
            }
            if (bg.has_value()) {
                tex_bg = static_cast<micropixel::Texture&&>(bg.value());
                g_tex_background = &tex_bg;
            }
            g_sprites_ok = true;
            app.log().Info("sokoban-l2: sprites loaded");
        } else {
            app.log().Info("sokoban-l2: sprites unavailable, using shapes");
        }
    }

    // Find current level (first unsolved)
    g_level = 0;
    for (int32_t i = 0; i < kLevelCount; ++i) {
        if (!IsLevelSolved(i)) { g_level = i; break; }
        g_level = i;
    }
    LoadLevel(g_level);
    ComputeGeometry();
    Render(renderer);
    app.log().Info("sokoban-l2: ready");

    bool swiping = false;
    Point swipe_origin{0, 0};

    app.Run([&](const micropixel::Event& event) {
        if (const micropixel::TouchEvent* touch = event.touch()) {
            if (touch->phase() == micropixel::TouchPhase::kDown) {
                swiping = true;
                swipe_origin = touch->position();
            } else if (touch->phase() == micropixel::TouchPhase::kUp && swiping) {
                swiping = false;
                const Point to = touch->position();
                const int32_t dx = to.x - swipe_origin.x;
                const int32_t dy = to.y - swipe_origin.y;
                const int32_t adx = dx < 0 ? -dx : dx;
                const int32_t ady = dy < 0 ? -dy : dy;
                const bool is_tap = adx < 8 && ady < 8;

                if (g_mode == Mode::kMenu) {
                    const int32_t total_pages = (kLevelCount + kMenuPerPage - 1) / kMenuPerPage;
                    if (is_tap) {
                        // Tap on a level tile to select it
                        const int32_t base_idx = g_menu_page * kMenuPerPage;
                        for (int32_t row = 0; row < kMenuPerPage; ++row) {
                            const int32_t idx = base_idx + row;
                            if (idx >= kLevelCount) break;
                            const int32_t y = kMenuY0 + row * (kMenuTile + kMenuGap);
                            if (swipe_origin.y >= y && swipe_origin.y < y + kMenuTile &&
                                swipe_origin.x >= kMenuX0 - 10 && swipe_origin.x < kMenuX0 + kMenuTile + 70) {
                                if (IsLevelUnlocked(idx)) {
                                    g_level = idx;
                                    LoadLevel(g_level);
                                    ComputeGeometry();
                                    g_mode = Mode::kGame;
                                    PlayTone(audio, 600U, 30U, 30U);
                                }
                                break;
                            }
                        }
                        // Tap left/right arrows for page navigation
                        if (swipe_origin.x < 100 && g_menu_page > 0) --g_menu_page;
                        else if (swipe_origin.x > 220 && g_menu_page < total_pages - 1) ++g_menu_page;
                    } else if (adx >= kSwipeTrigger || ady >= kSwipeTrigger) {
                        // Horizontal swipe = page navigation
                        if (adx > ady) {
                            if (dx < 0 && g_menu_page < total_pages - 1) ++g_menu_page;
                            else if (dx > 0 && g_menu_page > 0) --g_menu_page;
                        } else {
                            // Vertical swipe exits menu
                            g_mode = Mode::kGame;
                        }
                    }
                } else if (g_mode == Mode::kGame) {
                    if (is_tap) {
                        if (swipe_origin.y >= kBtnY - 4) {
                            // Bottom button bar
                            if (swipe_origin.x < 100) {
                                Undo();
                                PlayTone(audio, 240U, 30U, 30U);
                            } else if (swipe_origin.x >= 100 && swipe_origin.x < 210) {
                                StartDemo(g_level);
                                PlayTone(audio, 700U, 50U, 40U);
                            } else {
                                g_mode = Mode::kMenu;
                            }
                        } else if (g_solved) {
                            if (g_level + 1 < kLevelCount) {
                                ++g_level;
                                (void)storage.SetU32("solved_mask", g_solved_mask);
                                LoadLevel(g_level);
                                ComputeGeometry();
                            }
                        } else {
                            // Step toward tap
                            const Rect body = CellRect(g_player, 0);
                            const int32_t rx = swipe_origin.x - (body.x + body.width / 2);
                            const int32_t ry = swipe_origin.y - (body.y + body.height / 2);
                            if ((rx < 0 ? -rx : rx) > (ry < 0 ? -ry : ry)) {
                                TryMove(rx > 0 ? 1 : -1, 0, audio);
                            } else if (ry != 0 || rx != 0) {
                                TryMove(0, ry > 0 ? 1 : -1, audio);
                            }
                        }
                    } else if (adx >= kSwipeTrigger || ady >= kSwipeTrigger) {
                        if (adx > ady) TryMove(dx > 0 ? 1 : -1, 0, audio);
                        else TryMove(0, dy > 0 ? 1 : -1, audio);
                    }
                } else if (g_mode == Mode::kDemo) {
                    // Tap advances demo one step, long-press cancels
                    if (is_tap) {
                        DemoStep(audio);
                    } else {
                        g_mode = Mode::kGame;
                    }
                }
                Render(renderer);
            }
        } else if (event.type() == micropixel::EventType::kResume) {
            Render(renderer);
        }
    });

    // Save progress on exit
    (void)storage.SetU32("solved_mask", g_solved_mask);
    return 0;
}
