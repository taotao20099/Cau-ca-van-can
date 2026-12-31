/*
 * Câu Cá Vạn Cân - GBA Homebrew
 * Phiên bản gần giống bản cập nhật đầu của game gốc (~75%)
 * Có: thả cần, thanh lực, nâng cấp Cần/Dây/Mồi, nhiều loại cá,
 * vùng nước, skill câu, bán cá, vàng.
 *
 * Build với devkitPro / libgba hoặc tonc.
 * Tác giả: Grok (xAI) - 2026
 */

#include <gba_console.h>
#include <gba_video.h>
#include <gba_interrupt.h>
#include <gba_systemcalls.h>
#include <gba_input.h>
#include <gba_timers.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ===================== CẤU HÌNH GAME =====================
#define SCREEN_W 240
#define SCREEN_H 160

// Trạng thái game
enum GameState {
    STATE_TITLE,
    STATE_MENU,
    STATE_FISHING,
    STATE_REELING,
    STATE_RESULT,
    STATE_UPGRADE,
    STATE_SKILL,
    STATE_SELL
};

// Loại cá
typedef struct {
    const char* name;
    int min_weight;   // cân
    int max_weight;
    int base_value;   // vàng
    int difficulty;   // 1-10, ảnh hưởng thanh lực
    int rarity;       // 1-100, càng cao càng hiếm
} FishType;

// Skill câu
typedef struct {
    const char* name;
    const char* desc;
    int cost;         // vàng để mở
    int unlocked;
    int level;        // 0-5
    int power;        // hiệu ứng (giảm khó, tăng may, tăng lực...)
} Skill;

// Dữ liệu người chơi
typedef struct {
    int gold;
    int rod_level;    // 1-10  (giảm chance đứt)
    int line_level;   // 1-10  (cho phép cá nặng hơn / vùng sâu)
    int bait_level;   // 1-10  (tăng tỉ lệ cắn + cá hiếm)
    int current_area; // 0=nông, 1=trung, 2=sâu
    int fish_caught;  // số cá đang giữ để bán
    int total_weight;
} Player;

// ===================== DỮ LIỆU =====================
FishType fish_list[] = {
    {"Cá Rô",       5,   20,   30,  2,  80},
    {"Cá Chép",    20,   60,   80,  3,  60},
    {"Cá Lóc",     40,  120,  150,  4,  45},
    {"Cá Trê",     80,  200,  250,  5,  30},
    {"Cá Mập Nhỏ",150,  400,  500,  7,  15},
    {"Thủy Quái", 300,  999, 1200,  9,   5},  // Vạn cân kiểu
};

#define NUM_FISH (sizeof(fish_list)/sizeof(FishType))

Skill skills[] = {
    {"Thập Bát Điếu", "Tăng 15% tỉ lệ cá hiếm", 200, 0, 0, 15},
    {"Cửu Điếu Độc Cô", "Giảm 20% độ khó thanh lực", 350, 0, 0, 20},
    {"Thái Cực Câu", "Tăng lực kéo tối đa", 500, 0, 0, 25},
    {"May Mắn Ông Trời", "Tăng mạnh tỉ lệ cá boss", 800, 0, 0, 30},
};

#define NUM_SKILLS (sizeof(skills)/sizeof(Skill))

Player player;
enum GameState state = STATE_TITLE;

// Biến tạm thời khi câu
int tension = 50;          // 0-100
int tension_safe_min = 30;
int tension_safe_max = 70;
int fish_hp = 100;
int current_fish_idx = -1;
int current_weight = 0;
int bite_timer = 0;
int result_timer = 0;
int message_timer = 0;
char message[64];

// ===================== HÀM TIỆN ÍCH =====================
void clear_screen() {
    // Mode 3 - xóa màn hình đen
    u16* vram = (u16*)0x06000000;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        vram[i] = RGB5(0, 0, 0);
    }
}

void draw_rect(int x, int y, int w, int h, u16 color) {
    u16* vram = (u16*)0x06000000;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int px = x + i;
            int py = y + j;
            if (px >= 0 && px < SCREEN_W && py >= 0 && py < SCREEN_H) {
                vram[py * SCREEN_W + px] = color;
            }
        }
    }
}

void draw_text(int x, int y, const char* str, u16 color) {
    // Đơn giản: dùng console của libgba (đã init)
    // Hoặc tự vẽ font bitmap (ở đây dùng iprintf + console)
    iprintf("\x1b[%d;%dH%s", y, x, str);
}

void set_message(const char* msg) {
    strncpy(message, msg, 63);
    message[63] = 0;
    message_timer = 120; // ~2 giây
}

// ===================== LOGIC GAME =====================
void init_player() {
    player.gold = 100;
    player.rod_level = 1;
    player.line_level = 1;
    player.bait_level = 1;
    player.current_area = 0;
    player.fish_caught = 0;
    player.total_weight = 0;
}

int get_bite_chance() {
    int base = 25 + player.bait_level * 6;
    if (skills[0].unlocked) base += skills[0].power; // Thập Bát Điếu
    if (base > 90) base = 90;
    return base;
}

int choose_fish() {
    int area_bonus = player.current_area * 15;
    int roll = rand() % 100;
    int best = 0;
    int best_score = -1;

    for (int i = 0; i < NUM_FISH; i++) {
        int score = fish_list[i].rarity + area_bonus;
        if (skills[3].unlocked) score += 10; // May mắn
        if (roll < score && score > best_score) {
            best_score = score;
            best = i;
        }
    }
    // Ưu tiên cá phù hợp vùng
    if (player.current_area == 0 && best > 2) best = rand() % 3;
    if (player.current_area == 1 && best > 4) best = 2 + rand() % 3;
    return best;
}

void start_fishing() {
    state = STATE_FISHING;
    bite_timer = 60 + rand() % 120; // 1-3 giây
    current_fish_idx = -1;
    set_message("Dang cho ca can...");
}

void on_bite() {
    current_fish_idx = choose_fish();
    current_weight = fish_list[current_fish_idx].min_weight +
                     rand() % (fish_list[current_fish_idx].max_weight - fish_list[current_fish_idx].min_weight + 1);

    // Độ khó thanh lực
    int diff = fish_list[current_fish_idx].difficulty;
    if (skills[1].unlocked) diff -= (skills[1].power / 10); // Cửu Điếu
    if (diff < 1) diff = 1;

    tension_safe_min = 25 + diff * 2;
    tension_safe_max = 75 - diff * 2;
    if (tension_safe_max - tension_safe_min < 20) {
        tension_safe_min = 35;
        tension_safe_max = 65;
    }

    fish_hp = 80 + current_weight / 5;
    tension = 50;
    state = STATE_REELING;
    set_message("CA CAN ROI! Giu A de keo!");
}

void update_reeling() {
    u16 keys = keysHeld();

    // Người chơi giữ A để kéo
    if (keys & KEY_A) {
        tension += 2 + player.rod_level / 2;
        if (skills[2].unlocked) tension += 1; // Thái Cực
        fish_hp -= 1 + player.rod_level / 3;
    } else {
        tension -= 1;
    }

    // Cá giãy
    if (rand() % 30 == 0) {
        tension += (rand() % 15) - 5;
    }

    // Giới hạn
    if (tension < 0) tension = 0;
    if (tension > 100) tension = 100;

    // Kiểm tra đứt dây
    if (tension > 95 || tension < 5) {
        // Đứt
        state = STATE_RESULT;
        result_timer = 90;
        set_message("Dut day! Ca thoat...");
        current_fish_idx = -1;
        return;
    }

    // Kiểm tra câu được
    if (fish_hp <= 0) {
        state = STATE_RESULT;
        result_timer = 120;
        player.fish_caught++;
        player.total_weight += current_weight;
        char buf[64];
        sprintf(buf, "Cau duoc %s (%d can)!", fish_list[current_fish_idx].name, current_weight);
        set_message(buf);
    }
}

void sell_all() {
    if (player.fish_caught <= 0) {
        set_message("Khong co ca de ban!");
        return;
    }
    int earn = player.total_weight * 2 + player.fish_caught * 20;
    // Bonus skill
    if (skills[0].unlocked) earn = earn * 115 / 100;
    player.gold += earn;
    char buf[64];
    sprintf(buf, "Ban duoc %d vang!", earn);
    set_message(buf);
    player.fish_caught = 0;
    player.total_weight = 0;
}

// ===================== VẼ GIAO DIỆN =====================
void draw_title() {
    clear_screen();
    // Tiêu đề
    draw_rect(20, 30, 200, 40, RGB5(0, 15, 25));
    iprintf("\x1b[6;8H=== CAU CA VAN CAN ===");
    iprintf("\x1b[8;10HGBA Homebrew 2026");
    iprintf("\x1b[12;6HNhan START de bat dau");
    iprintf("\x1b[16;4HA = Cau  B = Nang cap  L = Skill");
}

void draw_hud() {
    char buf[48];
    sprintf(buf, "Vang:%d  Can:%d  Day:%d  Moi:%d", player.gold, player.rod_level, player.line_level, player.bait_level);
    iprintf("\x1b[1;1H%s", buf);

    const char* area_name[] = {"Nong", "Trung", "Sau"};
    sprintf(buf, "Vung: %s  Ca: %d", area_name[player.current_area], player.fish_caught);
    iprintf("\x1b[2;1H%s", buf);
}

void draw_fishing() {
    clear_screen();
    draw_hud();

    // Vẽ mặt nước
    draw_rect(0, 80, 240, 80, RGB5(0, 10, 20));
    draw_rect(0, 80, 240, 5, RGB5(5, 15, 25));

    iprintf("\x1b[10;6HDang cau... Cho ca can");
    iprintf("\x1b[12;8H(Nhan B de huy)");
}

void draw_reeling() {
    clear_screen();
    draw_hud();

    // Thanh lực
    draw_rect(20, 50, 200, 16, RGB5(5, 5, 5));
    // Vùng an toàn
    int safe_x = 20 + tension_safe_min * 2;
    int safe_w = (tension_safe_max - tension_safe_min) * 2;
    draw_rect(safe_x, 50, safe_w, 16, RGB5(0, 20, 0));
    // Thanh hiện tại
    int bar_x = 20 + tension * 2;
    draw_rect(bar_x - 3, 48, 6, 20, RGB5(31, 0, 0));

    // HP cá
    draw_rect(20, 80, 200, 10, RGB5(5, 5, 5));
    int hp_w = fish_hp * 2;
    if (hp_w > 200) hp_w = 200;
    draw_rect(20, 80, hp_w, 10, RGB5(0, 15, 25));

    if (current_fish_idx >= 0) {
        char buf[48];
        sprintf(buf, "%s - %d can", fish_list[current_fish_idx].name, current_weight);
        iprintf("\x1b[12;5H%s", buf);
    }
    iprintf("\x1b[14;4HGiu A de keo | Tha ra de giam luc");
}

void draw_result() {
    clear_screen();
    draw_hud();
    iprintf("\x1b[8;5H%s", message);
    iprintf("\x1b[12;6HNhan A de tiep tuc");
}

void draw_upgrade() {
    clear_screen();
    draw_hud();
    iprintf("\x1b[4;8H=== NANG CAP ===");
    iprintf("\x1b[6;2H1.Can cau (Lv%d) - %d vang", player.rod_level, 50 * player.rod_level);
    iprintf("\x1b[7;2H2.Day cau (Lv%d) - %d vang", player.line_level, 60 * player.line_level);
    iprintf("\x1b[8;2H3.Moi cau (Lv%d) - %d vang", player.bait_level, 40 * player.bait_level);
    iprintf("\x1b[10;2H4.Mo khoa vung sau - 300 vang");
    iprintf("\x1b[14;2HA/B/L/R chon | START quay lai");
}

void draw_skill_menu() {
    clear_screen();
    draw_hud();
    iprintf("\x1b[3;8H=== SKILL CAU ===");
    for (int i = 0; i < NUM_SKILLS; i++) {
        char status[16];
        if (skills[i].unlocked) sprintf(status, "Lv%d", skills[i].level + 1);
        else sprintf(status, "%dv", skills[i].cost);
        iprintf("\x1b[%d;2H%d.%s (%s)", 5 + i, i + 1, skills[i].name, status);
    }
    iprintf("\x1b[12;2HA/B/L/R chon skill | START quay lai");
}

// ===================== XỬ LÝ INPUT =====================
void handle_input() {
    scanKeys();
    u16 keys = keysDown();

    if (message_timer > 0) message_timer--;

    switch (state) {
        case STATE_TITLE:
            if (keys & KEY_START) {
                state = STATE_MENU;
            }
            break;

        case STATE_MENU:
            if (keys & KEY_A) start_fishing();
            if (keys & KEY_B) state = STATE_UPGRADE;
            if (keys & KEY_L) state = STATE_SKILL;
            if (keys & KEY_R) {
                sell_all();
                state = STATE_SELL;
                result_timer = 90;
            }
            if (keys & KEY_SELECT) {
                // Đổi vùng nếu đủ level dây
                if (player.line_level >= 3 && player.current_area < 2) {
                    player.current_area++;
                    set_message("Chuyen vung nuoc!");
                }
            }
            break;

        case STATE_FISHING:
            if (keys & KEY_B) {
                state = STATE_MENU;
                set_message("Huy cau");
            }
            bite_timer--;
            if (bite_timer <= 0) {
                if (rand() % 100 < get_bite_chance()) {
                    on_bite();
                } else {
                    bite_timer = 40 + rand() % 80;
                    set_message("Ca khong can... cho tiep");
                }
            }
            break;

        case STATE_REELING:
            update_reeling();
            break;

        case STATE_RESULT:
        case STATE_SELL:
            result_timer--;
            if (result_timer <= 0 || (keys & KEY_A)) {
                state = STATE_MENU;
            }
            break;

        case STATE_UPGRADE:
            if (keys & KEY_START) state = STATE_MENU;
            if (keys & KEY_A) { // Nâng cần
                int cost = 50 * player.rod_level;
                if (player.gold >= cost && player.rod_level < 10) {
                    player.gold -= cost;
                    player.rod_level++;
                    set_message("Nang can thanh cong!");
                } else set_message("Khong du vang hoac max!");
            }
            if (keys & KEY_B) { // Nâng dây
                int cost = 60 * player.line_level;
                if (player.gold >= cost && player.line_level < 10) {
                    player.gold -= cost;
                    player.line_level++;
                    set_message("Nang day thanh cong!");
                } else set_message("Khong du vang hoac max!");
            }
            if (keys & KEY_L) { // Nâng mồi
                int cost = 40 * player.bait_level;
                if (player.gold >= cost && player.bait_level < 10) {
                    player.gold -= cost;
                    player.bait_level++;
                    set_message("Nang moi thanh cong!");
                } else set_message("Khong du vang hoac max!");
            }
            if (keys & KEY_R) { // Mở vùng sâu
                if (player.gold >= 300 && player.current_area < 2) {
                    player.gold -= 300;
                    player.current_area = 2;
                    set_message("Mo khoa vung sau!");
                } else set_message("Can 300 vang!");
            }
            break;

        case STATE_SKILL:
            if (keys & KEY_START) state = STATE_MENU;
            // Mở skill
            if (keys & KEY_A && !skills[0].unlocked) {
                if (player.gold >= skills[0].cost) {
                    player.gold -= skills[0].cost;
                    skills[0].unlocked = 1;
                    set_message("Mo Thap Bat Dieu!");
                }
            }
            if (keys & KEY_B && !skills[1].unlocked) {
                if (player.gold >= skills[1].cost) {
                    player.gold -= skills[1].cost;
                    skills[1].unlocked = 1;
                    set_message("Mo Cuu Dieu Doc Co!");
                }
            }
            if (keys & KEY_L && !skills[2].unlocked) {
                if (player.gold >= skills[2].cost) {
                    player.gold -= skills[2].cost;
                    skills[2].unlocked = 1;
                    set_message("Mo Thai Cuc Cau!");
                }
            }
            if (keys & KEY_R && !skills[3].unlocked) {
                if (player.gold >= skills[3].cost) {
                    player.gold -= skills[3].cost;
                    skills[3].unlocked = 1;
                    set_message("Mo May Man Ong Troi!");
                }
            }
            break;
    }
}

// ===================== MAIN =====================
int main(void) {
    // Khởi tạo
    irqInit();
    irqEnable(IRQ_VBLANK);
    consoleDemoInit();  // Cho text
    // Chế độ đồ họa Mode 3 để vẽ hình
    REG_DISPCNT = MODE_3 | BG2_ENABLE;

    init_player();
    srand(42); // seed tạm

    while (1) {
        VBlankIntrWait();
        handle_input();

        // Vẽ theo state
        switch (state) {
            case STATE_TITLE:   draw_title(); break;
            case STATE_MENU:
                clear_screen();
                draw_hud();
                iprintf("\x1b[6;6H=== MENU CHINH ===");
                iprintf("\x1b[8;4HA: Di cau ca");
                iprintf("\x1b[9;4HB: Nang cap");
                iprintf("\x1b[10;4HL: Skill cau");
                iprintf("\x1b[11;4HR: Ban ca");
                iprintf("\x1b[12;4HSELECT: Doi vung (can day Lv3+)");
                if (message_timer > 0) iprintf("\x1b[15;2H%s", message);
                break;
            case STATE_FISHING: draw_fishing(); break;
            case STATE_REELING: draw_reeling(); break;
            case STATE_RESULT:
            case STATE_SELL:    draw_result(); break;
            case STATE_UPGRADE: draw_upgrade(); break;
            case STATE_SKILL:   draw_skill_menu(); break;
        }
    }
    return 0;
}
