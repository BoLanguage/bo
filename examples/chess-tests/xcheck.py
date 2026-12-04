# Cross-check examples/18-chess.bo against python-chess. Setup: uv venv /tmp/chessvenv && uv pip install --python /tmp/chessvenv/bin/python chess
# Usage: (from bo/) /tmp/chessvenv/bin/python examples/chess-tests/xcheck.py random|quiet FIRST_SEED END_SEED
# random: random games, all moves and promotions; quiet: 100 half-moves without pawn moves or captures
import random, subprocess, sys, chess

import os
BO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
DEMO = open(os.path.join(BO, "examples", "expected", "18-chess.out"), encoding="utf-8").read()

def ending(b):
    if b.is_checkmate(): return "Checkmate! " + ("Black" if b.turn == chess.WHITE else "White") + " wins."
    if b.is_stalemate(): return "Stalemate: it's a draw."
    if b.is_insufficient_material(): return "Draw by insufficient material."
    if b.is_repetition(3): return "Draw by threefold repetition."
    if b.halfmove_clock >= 100: return "Draw by the fifty-move rule."
    return None

def random_game(seed, maxply=400):
    rnd = random.Random(seed); b = chess.Board(); moves = []
    while len(moves) < maxply:
        legal = list(b.legal_moves)
        m = rnd.choice(legal); b.push(m); moves.append(m)
        e = ending(b)
        if e: return moves, e
    return moves, None

def quiet_game(seed):
    # 1.e4 e5 2.d4 d5, then 100 half-moves with no pawn move, capture or repetition
    rnd = random.Random(seed)
    b = chess.Board(); moves = []
    for u in ("e2e4", "e7e5", "d2d4", "d7d5"):
        m = chess.Move.from_uci(u); b.push(m); moves.append(m)
    def rec(n):
        if n == 0: return True
        cand = [m for m in b.legal_moves if not b.is_capture(m) and b.piece_type_at(m.from_square) != chess.PAWN]
        rnd.shuffle(cand)
        for m in cand:
            b.push(m)
            if not b.is_repetition(3) and not b.is_checkmate() and not b.is_stalemate() and (n == 1 or not b.is_check() or True):
                moves.append(m)
                if rec(n - 1): return True
                moves.pop()
            b.pop()
        return False
    assert rec(100)
    return moves, ending(b)

NAMES = {chess.QUEEN: "queen", chess.ROOK: "rook", chess.BISHOP: "bishop", chess.KNIGHT: "knight"}

def bo_move(m, rnd):
    sq = f"{chess.square_name(m.from_square)} {chess.square_name(m.to_square)}"
    if m.promotion is None or (m.promotion == chess.QUEEN and rnd.random() < 0.3):
        return sq + " move"
    name = NAMES[m.promotion]
    name = rnd.choice([name[0].upper() if m.promotion != chess.KNIGHT else "N",
                       name[0] if m.promotion != chess.KNIGHT else "n", name, name.upper(), name.capitalize()])
    return f'{sq} "{name}" promote'

def run_bo(moves):
    rnd = random.Random(len(moves))
    code = '"examples/18-chess.bo" require untimed 2 play ' + " ".join(bo_move(m, rnd) for m in moves) + " () DEPTH say"
    out = subprocess.run(["./c/bo", "-e", code], cwd=BO, capture_output=True, text=True).stdout
    out = out.removeprefix(DEMO)  # what the example prints when loaded
    msgs = [l for l in out.splitlines() if not (l[:1] in "12345678" and l[1:3] == "  ") and not l.startswith("   a")
            and not l.endswith("to move") and not l.startswith("Use ")]
    return msgs

mode = sys.argv[1]; seeds = range(int(sys.argv[2]), int(sys.argv[3]))
bad = 0
for s in seeds:
    moves, e = (random_game if mode == "random" else quiet_game)(s)
    msgs = run_bo(moves)
    errs = [m for m in msgs if "Illegal" in m or "no piece" in m or "Uncaught" in m or "over" in m]
    final = [m for m in msgs if m.startswith(("Checkmate", "Stalemate", "Draw"))]
    ok = not errs and msgs[-1] == "0" and final == ([e] if e else [])
    if not ok:
        bad += 1
        print(f"seed {s}: {len(moves)} plies, expected {e!r}, bo final {final}, errors {errs[:2]}, tail {msgs[-3:]}")
        print("  moves:", " ".join(m.uci() for m in moves))
print(f"{mode}: {len(seeds)} games, {bad} mismatches")
