#include "tictactoe.h"

namespace pet {
namespace {
constexpr int kLines[8][3] = {{0, 1, 2}, {3, 4, 5}, {6, 7, 8}, {0, 3, 6},
                              {1, 4, 7}, {2, 5, 8}, {0, 4, 8}, {2, 4, 6}};

bool Full(const TicTacToe::Board& b) {
    for (Cell c : b) {
        if (c == Cell::Empty) return false;
    }
    return true;
}
}  // namespace

bool TicTacToe::Play(int i, Cell who) {
    if (i < 0 || i >= 9 || board_[i] != Cell::Empty || Over()) return false;
    board_[i] = who;
    return true;
}

Cell TicTacToe::WinnerOf(const Board& b) {
    for (const auto& l : kLines) {
        if (b[l[0]] != Cell::Empty && b[l[0]] == b[l[1]] && b[l[1]] == b[l[2]]) return b[l[0]];
    }
    return Cell::Empty;
}

bool TicTacToe::Draw() const { return WinnerOf(board_) == Cell::Empty && Full(board_); }

std::array<int, 3> TicTacToe::WinningLine() const {
    for (const auto& l : kLines) {
        if (board_[l[0]] != Cell::Empty && board_[l[0]] == board_[l[1]] && board_[l[1]] == board_[l[2]]) {
            return {l[0], l[1], l[2]};
        }
    }
    return {-1, -1, -1};
}

// Score from the bot's point of view; faster wins score higher.
int TicTacToe::Minimax(Board& b, bool bot_turn, int depth) {
    Cell w = WinnerOf(b);
    if (w == Cell::Bot) return 10 - depth;
    if (w == Cell::Player) return depth - 10;
    if (Full(b)) return 0;
    int best = bot_turn ? -100 : 100;
    for (int i = 0; i < 9; ++i) {
        if (b[i] != Cell::Empty) continue;
        b[i] = bot_turn ? Cell::Bot : Cell::Player;
        int s = Minimax(b, !bot_turn, depth + 1);
        b[i] = Cell::Empty;
        if (bot_turn ? s > best : s < best) best = s;
    }
    return best;
}

int TicTacToe::BestBotMove(float random01) const {
    Board b = board_;
    int best_score = -100;
    int candidates[9];
    int n = 0;
    for (int i = 0; i < 9; ++i) {
        if (b[i] != Cell::Empty) continue;
        b[i] = Cell::Bot;
        int s = Minimax(b, false, 1);
        b[i] = Cell::Empty;
        if (s > best_score) {
            best_score = s;
            n = 0;
        }
        if (s == best_score) candidates[n++] = i;
    }
    if (n == 0) return -1;
    int pick = static_cast<int>(random01 * n);
    if (pick >= n) pick = n - 1;
    return candidates[pick];
}

}  // namespace pet
