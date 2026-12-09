// Tic-tac-toe rules + an unbeatable bot (minimax). Pure logic (host-testable).
#pragma once

#include <array>
#include <cstdint>

namespace pet {

enum class Cell : uint8_t { Empty, Player, Bot };

class TicTacToe {
public:
    using Board = std::array<Cell, 9>;

    void Reset() { board_.fill(Cell::Empty); }
    const Board& board() const { return board_; }
    bool Play(int index, Cell who);  // false if the cell is taken / out of range
    // Winner: Player, Bot, or Empty (none yet). Draw() is true when full with no winner.
    Cell Winner() const { return WinnerOf(board_); }
    bool Draw() const;
    bool Over() const { return Winner() != Cell::Empty || Draw(); }
    // Best move for the bot; `random01` (0..1) picks among equally good moves.
    int BestBotMove(float random01) const;
    // Winning line indices (valid when Winner() != Empty).
    std::array<int, 3> WinningLine() const;

    static Cell WinnerOf(const Board& b);

private:
    static int Minimax(Board& b, bool bot_turn, int depth);
    Board board_{};
};

}  // namespace pet
