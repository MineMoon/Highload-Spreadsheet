#include "spreadsheet.h"
#include <algorithm>

// версия 1
namespace v1_naive {

static uint64_t pack_key(uint32_t r, uint32_t c) {
    return (static_cast<uint64_t>(r) << 14) | c;
}

Spreadsheet::Spreadsheet()
    : row_heights_(MAX_ROWS, DEFAULT_ROW_HEIGHT),
      col_widths_(MAX_COLS, DEFAULT_COL_WIDTH) {}

void Spreadsheet::set_value(uint32_t row, uint32_t col, CellValue value) {
    if (row >= MAX_ROWS || col >= MAX_COLS) return;
    uint64_t k = pack_key(row, col);
    if (std::holds_alternative<std::monostate>(value)) {
        auto it = cells_.find(k);
        if (it != cells_.end()) {
            it->second.value = std::monostate{};
            if (!it->second.style.has_value()) cells_.erase(it);
        }
    } else {
        cells_[k].value = std::move(value);
    }
}

CellValue Spreadsheet::get_value(uint32_t row, uint32_t col) const {
    if (row >= MAX_ROWS || col >= MAX_COLS) return std::monostate{};
    auto it = cells_.find(pack_key(row, col));
    return (it == cells_.end()) ? std::monostate{} : it->second.value;
}

void Spreadsheet::set_style(uint32_t row, uint32_t col, const CellStyle& style) {
    if (row >= MAX_ROWS || col >= MAX_COLS) return;
    cells_[pack_key(row, col)].style = style;
}

void Spreadsheet::set_range_style(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2, const CellStyle& style) {
    if (r1 > r2) std::swap(r1, r2);
    if (c1 > c2) std::swap(c1, c2);
    r2 = std::min(r2, MAX_ROWS - 1);
    c2 = std::min(c2, MAX_COLS - 1);
    for (uint32_t r = r1; r <= r2; ++r) {
        for (uint32_t c = c1; c <= c2; ++c) {
            cells_[pack_key(r, c)].style = style;
        }
    }
}

CellStyle Spreadsheet::get_style(uint32_t row, uint32_t col) const {
    if (row >= MAX_ROWS || col >= MAX_COLS) return CellStyle{};
    auto it = cells_.find(pack_key(row, col));
    if (it == cells_.end() || !it->second.style.has_value()) return CellStyle{};
    return *it->second.style;
}

void Spreadsheet::clear_cell(uint32_t row, uint32_t col) {
    if (row < MAX_ROWS && col < MAX_COLS) cells_.erase(pack_key(row, col));
}

void Spreadsheet::clear_range(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2) {
    if (r1 > r2) std::swap(r1, r2);
    if (c1 > c2) std::swap(c1, c2);
    r2 = std::min(r2, MAX_ROWS - 1);
    c2 = std::min(c2, MAX_COLS - 1);

    uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * (c2 - c1 + 1);
    if (area <= cells_.size()) {
        for (uint32_t r = r1; r <= r2; ++r)
            for (uint32_t c = c1; c <= c2; ++c)
                cells_.erase(pack_key(r, c));
    } else {
        for (auto it = cells_.begin(); it != cells_.end(); ) {
            uint32_t r = static_cast<uint32_t>(it->first >> 14);
            uint32_t c = static_cast<uint32_t>(it->first & 0x3FFF);
            if (r >= r1 && r <= r2 && c >= c1 && c <= c2) it = cells_.erase(it);
            else ++it;
        }
    }
}

void Spreadsheet::set_row_height(uint32_t row, uint16_t h) { if (row < MAX_ROWS) row_heights_[row] = h; }
uint16_t Spreadsheet::get_row_height(uint32_t row) const { return (row < MAX_ROWS) ? row_heights_[row] : DEFAULT_ROW_HEIGHT; }
void Spreadsheet::set_col_width(uint32_t col, uint16_t w) { if (col < MAX_COLS) col_widths_[col] = w; }
uint16_t Spreadsheet::get_col_width(uint32_t col) const { return (col < MAX_COLS) ? col_widths_[col] : DEFAULT_COL_WIDTH; }

}

// версия 2
namespace v2_optimized {

// style pool
size_t StylePool::Hash::operator()(const CellStyle& s) const {
    size_t h = std::hash<uint32_t>{}(s.fg_color);
    h ^= std::hash<uint32_t>{}(s.bg_color) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<uint32_t>{}((s.font_size << 24) | (s.flags << 16) | (s.h_align << 8) | s.v_align);
    return h;
}

StylePool::StylePool() {
    CellStyle def{};
    styles_.push_back(def);
    lookup_[def] = 0; // id 0 — всегда стандартный стиль
}

uint32_t StylePool::intern(const CellStyle& style) {
    auto it = lookup_.find(style);
    if (it != lookup_.end()) return it->second;
    uint32_t id = static_cast<uint32_t>(styles_.size());
    styles_.push_back(style);
    lookup_[style] = id;
    return id;
}

// string pool
uint32_t StringPool::acquire(const std::string& str) {
    auto it = lookup_.find(str);
    if (it != lookup_.end()) {
        entries_[it->second].ref_count++;
        return it->second;
    }
    uint32_t id = 0;
    if (!free_ids_.empty()) {
        id = free_ids_.back();
        free_ids_.pop_back();
        entries_[id] = Entry{str, 1};
    } else {
        id = static_cast<uint32_t>(entries_.size());
        entries_.push_back(Entry{str, 1});
    }
    lookup_[str] = id;
    return id;
}

void StringPool::release(uint32_t id) {
    if (--entries_[id].ref_count == 0) {
        lookup_.erase(entries_[id].text);
        std::string().swap(entries_[id].text); // освобождаем память строки в куче
        free_ids_.push_back(id);
    }
}

void StringPool::shrink_if_possible() {
    while (!entries_.empty() && entries_.back().ref_count == 0) {
        entries_.pop_back();
    }
    if (entries_.empty()) {
        free_ids_.clear();
        entries_.shrink_to_fit();
        free_ids_.shrink_to_fit();
    }
}

// пул ячеек (вектор + хеширование без new на каждый объект)
Spreadsheet::Spreadsheet() : cells_(64) {}

size_t Spreadsheet::hash_coord(uint32_t r, uint32_t c) {
    uint64_t x = (static_cast<uint64_t>(r) << 14) | c;
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    return static_cast<size_t>(x);
}

void Spreadsheet::rehash_cells(size_t new_cap) {
    std::vector<Cell> new_cells(new_cap);
    for (const Cell& c : cells_) {
        if (c.state != 1) continue; // Переносим только живые ячейки, удалённые отбрасываем
        size_t pos = hash_coord(c.row, c.col) % new_cap;
        while (new_cells[pos].state == 1) {
            pos = (pos + 1 == new_cap) ? 0 : pos + 1;
        }
        new_cells[pos] = c;
    }
    cells_.swap(new_cells); // Старый большой буфер мгновенно освобождается в куче!
    tombstones_ = 0;
}

void Spreadsheet::maybe_shrink_cells() {
    size_t cap = cells_.size();
    if (cap > 64 && active_cells_ * 100 < cap * 25) {
        rehash_cells(std::max<size_t>(64, (active_cells_ * 10) / 6));
    }
}

const Spreadsheet::Cell* Spreadsheet::find_cell(uint32_t r, uint32_t c) const {
    size_t cap = cells_.size();
    size_t pos = hash_coord(r, c) % cap;
    while (cells_[pos].state != 0) {
        if (cells_[pos].state == 1 && cells_[pos].row == r && cells_[pos].col == c) {
            return &cells_[pos];
        }
        pos = (pos + 1 == cap) ? 0 : pos + 1;
    }
    return nullptr;
}

Spreadsheet::Cell* Spreadsheet::find_or_insert_cell(uint32_t r, uint32_t c) {
    // расширение на 1.5x при заполнении 78% (учитывая и живые, и удалённые слоты)
    if ((active_cells_ + tombstones_ + 1) * 100 >= cells_.size() * 78) {
        size_t next_cap = (active_cells_ * 100 >= cells_.size() * 60)
                          ? (cells_.size() * 3) / 2
                          : cells_.size(); // если много tombstones — просто очистка их без роста
        rehash_cells(std::max<size_t>(64, next_cap));
    }

    size_t cap = cells_.size();
    size_t pos = hash_coord(r, c) % cap;
    size_t first_tombstone = cap;

    while (cells_[pos].state != 0) {
        if (cells_[pos].state == 1 && cells_[pos].row == r && cells_[pos].col == c) {
            return &cells_[pos]; // нашли существующую
        }
        if (cells_[pos].state == 2 && first_tombstone == cap) {
            first_tombstone = pos; // запоминаем первый освободившийся слот для переиспользования
        }
        pos = (pos + 1 == cap) ? 0 : pos + 1;
    }

    size_t target = (first_tombstone != cap) ? first_tombstone : pos;
    if (cells_[target].state == 2) --tombstones_;

    cells_[target] = Cell{};
    cells_[target].row = r;
    cells_[target].col = static_cast<uint16_t>(c);
    cells_[target].state = 1;
    ++active_cells_;
    return &cells_[target];
}

void Spreadsheet::set_value(uint32_t row, uint32_t col, CellValue value) {
    if (row >= MAX_ROWS || col >= MAX_COLS) return;

    if (std::holds_alternative<std::monostate>(value)) {
        // если ставим пустоту - чистим значение; если и стиля нет — удаляем слот
        Cell* cell = const_cast<Cell*>(find_cell(row, col));
        if (!cell) return;
        if (cell->val_type == 3) strings_.release(cell->payload.str_id);
        cell->val_type = 0;
        if (cell->style_seq == 0) clear_cell(row, col);
        return;
    }

    uint32_t new_sid = 0;
    uint8_t new_type = 0;
    if (const auto* sv = std::get_if<std::string>(&value)) {
        new_sid = strings_.acquire(*sv);
        new_type = 3;
    }

    Cell* cell = find_or_insert_cell(row, col);
    if (cell->val_type == 3) strings_.release(cell->payload.str_id);

    if (const auto* iv = std::get_if<int64_t>(&value)) {
        cell->val_type = 1;
        cell->payload.as_int = *iv;
    } else if (const auto* dv = std::get_if<double>(&value)) {
        cell->val_type = 2;
        cell->payload.as_double = *dv;
    } else if (new_type == 3) {
        cell->val_type = 3;
        cell->payload.str_id = new_sid;
    }
}

CellValue Spreadsheet::get_value(uint32_t row, uint32_t col) const {
    if (row >= MAX_ROWS || col >= MAX_COLS) return std::monostate{};
    const Cell* c = find_cell(row, col);
    if (!c) return std::monostate{};
    if (c->val_type == 1) return c->payload.as_int;
    if (c->val_type == 2) return c->payload.as_double;
    if (c->val_type == 3) return strings_.get(c->payload.str_id);
    return std::monostate{};
}

void Spreadsheet::set_style(uint32_t row, uint32_t col, const CellStyle& style) {
    if (row >= MAX_ROWS || col >= MAX_COLS) return;
    Cell* cell = find_or_insert_cell(row, col);
    cell->style_id = styles_.intern(style);
    cell->style_seq = next_seq_++;
}

void Spreadsheet::set_range_style(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2, const CellStyle& style) {
    if (r1 > r2) std::swap(r1, r2);
    if (c1 > c2) std::swap(c1, c2);
    r2 = std::min(r2, MAX_ROWS - 1);
    c2 = std::min(c2, MAX_COLS - 1);
    if (r1 == r2 && c1 == c2) { set_style(r1, c1, style); return; }

    ranges_.push_back(StyleRange{r1, r2, static_cast<uint16_t>(c1), static_cast<uint16_t>(c2),
                                 styles_.intern(style), next_seq_++, true});
    ++alive_ranges_;
}

CellStyle Spreadsheet::get_style(uint32_t row, uint32_t col) const {
    if (row >= MAX_ROWS || col >= MAX_COLS) return CellStyle{};

    uint32_t best_seq = 0;
    uint32_t best_sid = 0;

    if (const Cell* c = find_cell(row, col)) {
        best_seq = c->style_seq;
        best_sid = c->style_id;
    }

    // идём с конца (от самых новых слоёв к старым); как только seq меньше найденного — стоп
    for (auto it = ranges_.rbegin(); it != ranges_.rend(); ++it) {
        if (!it->alive) continue;
        if (it->seq <= best_seq) break;
        if (row >= it->r1 && row <= it->r2 && col >= it->c1 && col <= it->c2) {
            best_sid = it->style_id;
            break;
        }
    }
    return styles_.get(best_sid);
}

void Spreadsheet::clear_cell(uint32_t row, uint32_t col) {
    if (row >= MAX_ROWS || col >= MAX_COLS) return;
    Cell* c = const_cast<Cell*>(find_cell(row, col));
    if (!c) return;
    if (c->val_type == 3) strings_.release(c->payload.str_id);
    c->state = 2; // помечаем слот как удалённый (tombstone)
    --active_cells_;
    ++tombstones_;
    maybe_shrink_cells();
}

void Spreadsheet::clear_range(uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2) {
    if (r1 > r2) std::swap(r1, r2);
    if (c1 > c2) std::swap(c1, c2);
    r2 = std::min(r2, MAX_ROWS - 1);
    c2 = std::min(c2, MAX_COLS - 1);

    // удаляем все ячейки, попавшие в зону
    for (Cell& c : cells_) {
        if (c.state == 1 && c.row >= r1 && c.row <= r2 && c.col >= c1 && c.col <= c2) {
            if (c.val_type == 3) strings_.release(c.payload.str_id);
            c.state = 2;
            --active_cells_;
            ++tombstones_;
        }
    }
    maybe_shrink_cells();
    strings_.shrink_if_possible();

    // удаляем диапазоны стилей, которые целиком накрыты очисткой
    bool has_underneath = false;
    for (auto& rg : ranges_) {
        if (!rg.alive) continue;
        if (rg.r1 >= r1 && rg.r2 <= r2 && rg.c1 >= c1 && rg.c2 <= c2) {
            rg.alive = false;
            --alive_ranges_;
        } else if (!(rg.r2 < r1 || rg.r1 > r2 || rg.c2 < c1 || rg.c1 > c2)) {
            if (rg.style_id != 0) has_underneath = true;
        }
    }

    // сжимаем вектор диапазонов, если мёртвых больше половины
    if (ranges_.size() > 64 && alive_ranges_ * 2 < ranges_.size()) {
        std::vector<StyleRange> compacted;
        compacted.reserve(alive_ranges_);
        for (const auto& rg : ranges_) {
            if (rg.alive) compacted.push_back(rg);
        }
        ranges_.swap(compacted);
    }

    // если под зоной остался кусок другого большого диапазона — кладём слой сброса (ID 0)
    if (has_underneath) {
        ranges_.push_back(StyleRange{r1, r2, static_cast<uint16_t>(c1), static_cast<uint16_t>(c2),
                                     0, next_seq_++, true});
        ++alive_ranges_;
    }
}

void Spreadsheet::set_row_height(uint32_t row, uint16_t h) {
    if (row >= MAX_ROWS) return;
    if (h == DEFAULT_ROW_HEIGHT) row_heights_.erase(row);
    else row_heights_[row] = h;
}
uint16_t Spreadsheet::get_row_height(uint32_t row) const {
    auto it = row_heights_.find(row);
    return (it == row_heights_.end()) ? DEFAULT_ROW_HEIGHT : it->second;
}

void Spreadsheet::set_col_width(uint32_t col, uint16_t w) {
    if (col >= MAX_COLS) return;
    if (w == DEFAULT_COL_WIDTH) col_widths_.erase(static_cast<uint16_t>(col));
    else col_widths_[static_cast<uint16_t>(col)] = w;
}
uint16_t Spreadsheet::get_col_width(uint32_t col) const {
    auto it = col_widths_.find(static_cast<uint16_t>(col));
    return (it == col_widths_.end()) ? DEFAULT_COL_WIDTH : it->second;
}

size_t Spreadsheet::total_memory_bytes() const {
    return cells_.capacity() * sizeof(Cell) +
           ranges_.capacity() * sizeof(StyleRange) +
           row_heights_.size() * 32 + col_widths_.size() * 32;
}

}