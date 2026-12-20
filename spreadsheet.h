#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>
#include <unordered_map>
#include <optional>

constexpr uint32_t MAX_ROWS = 1048576; // 2^20
constexpr uint32_t MAX_COLS = 16384;   // 2^14
constexpr uint16_t DEFAULT_ROW_HEIGHT = 20;
constexpr uint16_t DEFAULT_COL_WIDTH  = 100;

using CellValue = std::variant<std::monostate, int64_t, double, std::string>;

struct CellStyle {
    uint32_t fg_color = 0x000000FF;
    uint32_t bg_color = 0xFFFFFFFF;
    uint8_t font_size = 11;
    uint8_t flags = 0;   // Bold/Italic/Underline
    uint8_t h_align = 0;
    uint8_t v_align = 0;

    bool operator==(const CellStyle& o) const {
        return fg_color == o.fg_color && bg_color == o.bg_color &&
               font_size == o.font_size && flags == o.flags &&
               h_align == o.h_align && v_align == o.v_align;
    }
    bool operator!=(const CellStyle& o) const { return !(*this == o); }
};

// версия 1
namespace v1_naive {

struct NaiveCell {
    CellValue value;
    std::optional<CellStyle> style;
};

class Spreadsheet {
public:
    Spreadsheet();
    void set_value(uint32_t row, uint32_t col, CellValue value);
    CellValue get_value(uint32_t row, uint32_t col) const;

    void set_style(uint32_t row, uint32_t col, const CellStyle& style);
    void set_range_style(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2, const CellStyle& style);
    CellStyle get_style(uint32_t row, uint32_t col) const;

    void clear_cell(uint32_t row, uint32_t col);
    void clear_range(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2);

    void set_row_height(uint32_t row, uint16_t height);
    uint16_t get_row_height(uint32_t row) const;
    void set_col_width(uint32_t col, uint16_t width);
    uint16_t get_col_width(uint32_t col) const;

    size_t active_cell_count() const { return cells_.size(); }

private:
    std::unordered_map<uint64_t, NaiveCell> cells_;
    std::vector<uint16_t> row_heights_;
    std::vector<uint16_t> col_widths_;
};

}

// версия 2
namespace v2_optimized {

// пул уникальных стилей 
class StylePool {
public:
    StylePool();
    uint32_t intern(const CellStyle& style);
    const CellStyle& get(uint32_t id) const { return styles_[id]; }

private:
    struct Hash {
        size_t operator()(const CellStyle& s) const;
    };
    std::vector<CellStyle> styles_;
    std::unordered_map<CellStyle, uint32_t, Hash> lookup_;
};

// пул строк (убираем дубликаты + освобождаем память при ref_count == 0)
class StringPool {
public:
    uint32_t acquire(const std::string& str);
    void release(uint32_t id);
    const std::string& get(uint32_t id) const { return entries_[id].text; }
    void shrink_if_possible();

private:
    struct Entry {
        std::string text;
        uint32_t ref_count = 0;
    };
    std::vector<Entry> entries_;
    std::vector<uint32_t> free_ids_;
    std::unordered_map<std::string, uint32_t> lookup_;
};

class Spreadsheet {
public:
    struct Cell {
        union {
            int64_t  as_int;
            double   as_double;
            uint32_t str_id;
        } payload{};             // 8 байт
        uint32_t row = 0;        // 4 байта
        uint32_t style_id = 0;   // 4 байта
        uint32_t style_seq = 0;  // 4 байта (порядок вызова стиля)
        uint16_t col = 0;        // 2 байта
        uint8_t  val_type = 0;   // 1 байт: 0=Empty, 1=Int, 2=Double, 3=String
        uint8_t  state = 0;      // 1 байт: 0=пусто, 1=занято, 2=удалено (tombstone)
        // итого 24 байта без padding.
    };

    Spreadsheet();

    void set_value(uint32_t row, uint32_t col, CellValue value);
    CellValue get_value(uint32_t row, uint32_t col) const;

    void set_style(uint32_t row, uint32_t col, const CellStyle& style);
    void set_range_style(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2, const CellStyle& style);
    CellStyle get_style(uint32_t row, uint32_t col) const;

    void clear_cell(uint32_t row, uint32_t col);
    void clear_range(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2);

    void set_row_height(uint32_t row, uint16_t height);
    uint16_t get_row_height(uint32_t row) const;
    void set_col_width(uint32_t col, uint16_t width);
    uint16_t get_col_width(uint32_t col) const;

    size_t active_cell_count() const { return active_cells_; }
    size_t total_memory_bytes() const;

private:
    struct StyleRange {
        uint32_t r1, r2;
        uint16_t c1, c2;
        uint32_t style_id; // 0 = сброс к дефолту
        uint32_t seq;
        bool alive = true;
    };

    StylePool styles_;
    StringPool strings_;

    // предвыделенный массив-пул слотов ячеек (0 фрагментации, кэш-локальность)
    std::vector<Cell> cells_;
    size_t active_cells_ = 0;
    size_t tombstones_   = 0;

    // слои диапазонного форматирования (вместо создания миллионов пустых ячеек)
    std::vector<StyleRange> ranges_;
    size_t alive_ranges_ = 0;
    uint32_t next_seq_   = 1;

    // разреженное хранение нестандартных размеров строк/столбцов
    std::unordered_map<uint32_t, uint16_t> row_heights_;
    std::unordered_map<uint16_t, uint16_t> col_widths_;

    static size_t hash_coord(uint32_t r, uint32_t c);
    const Cell* find_cell(uint32_t r, uint32_t c) const;
    Cell* find_or_insert_cell(uint32_t r, uint32_t c);
    void rehash_cells(size_t new_cap);
    void maybe_shrink_cells();
};

} // namespace v2_optimized