#include "spreadsheet.h"
#include <iostream>
#include <cassert>
#include <chrono>
#include <random>
#include <cstring>
#include <iomanip>

// хэш функция для сверки на этапе 6 (гарантирует равенство v1 и v2)
static inline void hash_combine(uint64_t& h, uint64_t val) {
    val ^= val >> 30;
    val *= 0xbf58476d1ce4e5b9ULL;
    h ^= val + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
}

static uint64_t hash_value(const CellValue& v) {
    uint64_t h = v.index();
    if (const int64_t* iv = std::get_if<int64_t>(&v)) {
        hash_combine(h, static_cast<uint64_t>(*iv));
    } else if (const double* dv = std::get_if<double>(&v)) {
        uint64_t bits = 0;
        std::memcpy(&bits, dv, sizeof(double));
        hash_combine(h, bits);
    } else if (const std::string* sv = std::get_if<std::string>(&v)) {
        for (unsigned char ch : *sv) hash_combine(h, ch);
    }
    return h;
}

static uint64_t hash_style(const CellStyle& s) {
    uint64_t h = s.fg_color;
    hash_combine(h, s.bg_color);
    hash_combine(h, s.font_size);
    hash_combine(h, s.flags);
    hash_combine(h, s.h_align);
    hash_combine(h, s.v_align);
    return h;
}

// юнит-тесты (сравнение v1_naive и v2_optimized на граничных случаях)
template <typename Sheet>
void test_basic_contract() {
    Sheet s;
    assert(std::holds_alternative<std::monostate>(s.get_value(0, 0)));
    assert(s.get_row_height(500000) == DEFAULT_ROW_HEIGHT);
    assert(s.get_col_width(10000) == DEFAULT_COL_WIDTH);

    // Проверка крайних координат листа
    s.set_value(MAX_ROWS - 1, MAX_COLS - 1, int64_t(42));
    assert(std::get<int64_t>(s.get_value(MAX_ROWS - 1, MAX_COLS - 1)) == 42);

    // Перезапись разных типов (int -> double -> string -> Empty)
    s.set_value(10, 10, int64_t(100));
    s.set_value(10, 10, 3.14);
    assert(std::get<double>(s.get_value(10, 10)) == 3.14);
    s.set_value(10, 10, std::string("Hello Highload"));
    assert(std::get<std::string>(s.get_value(10, 10)) == "Hello Highload");
    s.set_value(10, 10, CellValue{});
    assert(std::holds_alternative<std::monostate>(s.get_value(10, 10)));

    // Проверка приоритета слоев стилей (последний вызов побеждает)
    CellStyle s1{0x111111FF, 0xAAAAAAFF, 12, 1, 0, 0};
    CellStyle s2{0x222222FF, 0xBBBBBBFF, 14, 2, 1, 1};
    CellStyle s3{0x333333FF, 0xCCCCCCFF, 16, 4, 2, 2};
    CellStyle def{};

    s.set_range_style(0, 0, 10, 10, s1);
    s.set_style(5, 5, s2);
    assert(s.get_style(5, 5) == s2);
    assert(s.get_style(5, 6) == s1);

    // Диапазонный стиль поверх точечного должен перебить точечный!
    s.set_range_style(4, 4, 6, 6, s3);
    assert(s.get_style(5, 5) == s3);

    // clear_range должен сбросить и значения, и наслоенные стили в зоне
    s.set_value(5, 5, int64_t(999));
    s.clear_range(5, 5, 6, 6);
    assert(std::holds_alternative<std::monostate>(s.get_value(5, 5)));
    assert(s.get_style(5, 5) == def);
    assert(s.get_style(4, 4) == s3); // вне очищенной зоны стиль остался
    assert(s.get_style(1, 1) == s1); // базовый стиль остался

    // Пустая ячейка может иметь точечный стиль, clear_cell сбрасывает его
    s.set_style(100, 100, s2);
    assert(std::holds_alternative<std::monostate>(s.get_value(100, 100)));
    assert(s.get_style(100, 100) == s2);
    s.clear_cell(100, 100);
    assert(s.get_style(100, 100) == def);

    // Размеры строк и столбцов
    s.set_row_height(123, 55);
    s.set_col_width(45, 250);
    assert(s.get_row_height(123) == 55);
    assert(s.get_col_width(45) == 250);
    s.set_row_height(123, DEFAULT_ROW_HEIGHT);
    assert(s.get_row_height(123) == DEFAULT_ROW_HEIGHT);
}

void run_tests() {
    std::cout << "[Tests] Running v1_naive contract tests... ";
    test_basic_contract<v1_naive::Spreadsheet>();
    std::cout << "OK\n";

    std::cout << "[Tests] Running v2_optimized contract tests... ";
    test_basic_contract<v2_optimized::Spreadsheet>();
    std::cout << "OK\n";
}


template <typename Sheet>
uint64_t run_benchmark_scenario(const char* label) {
    using Clock = std::chrono::high_resolution_clock;
    auto total_start = Clock::now();

    Sheet sheet;

    // Подготовка пула из 100 фраз длиной 25-50 байт
    std::vector<std::string> phrase_pool(100);
    for (int i = 0; i < 100; ++i) {
        std::string base = "Status_Code_Record_Item_" + std::to_string(i) + "_";
        while (base.size() < 25 + (i % 25)) base += 'x';
        phrase_pool[i] = std::move(base);
    }

    CellStyle style1{0x101010FF, 0xEEEEEEFF, 11, 0, 0, 0};
    CellStyle style2{0xFFFFFFFF, 0x204080FF, 12, 1, 1, 1};
    CellStyle style3{0x000000FF, 0xF5F5F5FF, 11, 0, 0, 0};
    CellStyle style4{0xFF0000FF, 0xFFFFCCFF, 11, 3, 2, 1};
    CellStyle style5{0x008800FF, 0xCCFFCCFF, 10, 2, 0, 2};
    CellStyle style6{0x0000FFFF, 0xDDEEFF00, 13, 4, 1, 0};

    std::mt19937_64 rng(42);

    // 1. пустой лист и сетка
    auto t1_s = Clock::now();
    for (uint32_t r = 0; r < 150000; ++r) sheet.set_row_height(r, 28);
    for (uint32_t c = 0; c < 1000; ++c) sheet.set_col_width(c, 160);
    sheet.set_range_style(0, 0, MAX_ROWS - 1, 3, style1);
    auto t1_e = Clock::now();

    // 2. плотный импорт (25 000 x 20 = 500 000 ячеек)
    auto t2_s = Clock::now();
    for (uint32_t r = 0; r < 25000; ++r) {
        for (uint32_t c = 0; c < 20; ++c) {
            uint64_t idx = r * 20 + c;
            if (idx % 2 == 0) {
                if (idx % 4 == 0) sheet.set_value(r, c, static_cast<int64_t>(idx * 3 + 7));
                else              sheet.set_value(r, c, static_cast<double>(idx) * 0.25);
            } else {
                sheet.set_value(r, c, phrase_pool[idx % 100]);
            }
        }
    }
    sheet.set_range_style(0, 0, 0, 19, style2); // шапка
    for (int i = 0; i < 5000; ++i) {
        uint32_t zr = static_cast<uint32_t>(i * 2 + 1); // каждая 2-я строка (1..9999)
        sheet.set_range_style(zr, 0, zr, 19, style3);
    }
    for (int i = 0; i < 25000; ++i) {
        uint32_t pr = static_cast<uint32_t>(rng() % 25000);
        uint32_t pc = static_cast<uint32_t>(rng() % 20);
        sheet.set_style(pr, pc, style4);
    }
    auto t2_e = Clock::now();

    // 3. края листа (20 000 случайных координат) 
    auto t3_s = Clock::now();
    std::vector<std::pair<uint32_t, uint32_t>> edge_coords;
    edge_coords.reserve(20000);
    for (int i = 0; i < 20000; ++i) {
        uint32_t rr = static_cast<uint32_t>(rng() % MAX_ROWS);
        uint32_t rc = static_cast<uint32_t>(rng() % MAX_COLS);
        edge_coords.emplace_back(rr, rc);
        sheet.set_value(rr, rc, phrase_pool[i % 100]);
        sheet.set_style(rr, rc, style5);
        sheet.set_row_height(rr, 45);
        sheet.set_col_width(rc, 220);
    }
    auto t3_e = Clock::now();

    // 4. Массовая очистка
    auto t4_s = Clock::now();
    sheet.clear_range(1, 0, 8000, 19);
    for (uint32_t r = 8001; r <= 20500; ++r) {
        for (uint32_t c = 0; c < 20; ++c) {
            sheet.clear_cell(r, c); // 12500 * 20 = 250 000 ячеек
        }
    }
    for (uint32_t r = 0; r < 140000; ++r) sheet.set_row_height(r, DEFAULT_ROW_HEIGHT);
    for (uint32_t c = 0; c < 900; ++c) sheet.set_col_width(c, DEFAULT_COL_WIDTH);
    auto t4_e = Clock::now();

    // 5. Повторная нагрузка
    auto t5_s = Clock::now();
    for (int i = 0; i < 50000; ++i) {
        uint32_t r = 30000 + static_cast<uint32_t>(i / 20);
        uint32_t c = static_cast<uint32_t>(i % 20);
        sheet.set_value(r, c, static_cast<int64_t>(i * 11));
    }
    for (int i = 0; i < 1000; ++i) {
        uint32_t r1 = static_cast<uint32_t>((i * 73) % 50000);
        uint32_t c1 = static_cast<uint32_t>((i * 7) % 100);
        sheet.set_range_style(r1, c1, r1 + 99, c1 + 9, style6); // 100 x 10
    }
    auto t5_e = Clock::now();

    // 6. Контрольная сверка
    auto t6_s = Clock::now();
    uint64_t checksum = 0;

    // 1. выборка по плотной и очищенной зонам (шаг 17 строк, все 20 столбцов)
    for (uint32_t r = 0; r < 33000; r += 17) {
        for (uint32_t c = 0; c < 20; ++c) {
            hash_combine(checksum, hash_value(sheet.get_value(r, c)));
            hash_combine(checksum, hash_style(sheet.get_style(r, c)));
        }
    }
    // граничные координаты и столбцы с глобальной заливкой
    uint32_t boundary_rows[] = {0, 1, 8000, 8001, 24999, 500000, MAX_ROWS - 1};
    for (uint32_t r : boundary_rows) {
        for (uint32_t c = 0; c < 5; ++c) {
            hash_combine(checksum, hash_value(sheet.get_value(r, c)));
            hash_combine(checksum, hash_style(sheet.get_style(r, c)));
        }
    }
    // 3. все краевые координаты
    for (const auto& p : edge_coords) {
        hash_combine(checksum, hash_value(sheet.get_value(p.first, p.second)));
        hash_combine(checksum, hash_style(sheet.get_style(p.first, p.second)));
        hash_combine(checksum, sheet.get_row_height(p.first));
        hash_combine(checksum, sheet.get_col_width(p.second));
    }
    // 4. выборка высот строк и ширин столбцов
    for (uint32_t r = 0; r < 160000; r += 100) hash_combine(checksum, sheet.get_row_height(r));
    for (uint32_t c = 0; c < 1200; c += 5)     hash_combine(checksum, sheet.get_col_width(c));

    auto t6_e = Clock::now();
    auto total_end = Clock::now();

    auto ms = [](auto a, auto b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };

    std::cout << "\nBenchmark [" << label << "]\n";
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "  Stage 1 (Empty + 4.19M style) : " << ms(t1_s, t1_e) << " ms\n";
    std::cout << "  Stage 2 (Dense 500k + zebra)  : " << ms(t2_s, t2_e) << " ms\n";
    std::cout << "  Stage 3 (Edges 20k random)    : " << ms(t3_s, t3_e) << " ms\n";
    std::cout << "  Stage 4 (Mass clear + sizes)  : " << ms(t4_s, t4_e) << " ms\n";
    std::cout << "  Stage 5 (Repeat 50k + 1k rng) : " << ms(t5_s, t5_e) << " ms\n";
    std::cout << "  Stage 6 (Verification hash)   : " << ms(t6_s, t6_e) << " ms\n";
    std::cout << "  TOTAL TIME                    : " << ms(total_start, total_end) << " ms\n";
    std::cout << "  Active value cells remaining  : " << sheet.active_cell_count() << "\n";
    if constexpr (std::is_same_v<Sheet, v2_optimized::Spreadsheet>) {
        std::cout << "  v2 total tracked RAM          : "
                  << (sheet.total_memory_bytes() / (1024.0 * 1024.0)) << " MB ("
                  << (sheet.total_memory_bytes() / std::max<size_t>(1, sheet.active_cell_count()))
                  << " bytes/active cell incl. all maps & layers)\n";
    }
    std::cout << "  CHECKSUM                      : 0x" << std::hex << checksum << std::dec << "\n";

    return checksum;
}

int main(int argc, char** argv) {
    std::string mode = (argc > 1) ? argv[1] : "all";

    if (mode == "test") {
        run_tests();
        return 0;
    }

    if (mode == "v1") {
        run_benchmark_scenario<v1_naive::Spreadsheet>("v1_naive");
        return 0;
    }

    if (mode == "v2") {
        run_benchmark_scenario<v2_optimized::Spreadsheet>("v2_optimized");
        return 0;
    }

    // режим по умолчанию: тесты + сравнение v1 и v2 + проверка идентичности хешей
    run_tests();
    uint64_t h1 = run_benchmark_scenario<v1_naive::Spreadsheet>("v1_naive");
    uint64_t h2 = run_benchmark_scenario<v2_optimized::Spreadsheet>("v2_optimized");

    std::cout << std::endl;
    if (h1 == h2) {
        std::cout << "[PASS] Checksums MATCH identically! (0x" << std::hex << h1 << std::dec << ")\n";
    } else {
        std::cout << "[FAIL] Checksum mismatch!\n";
        return 1;
    }
    return 0;
}

// valgrind --tool=massif --massif-out-file=massif_v2.out ./spreadsheet v2
// ms_print massif_v2.out | head -n 60
