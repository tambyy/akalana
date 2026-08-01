# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Akalana is the native C++ engine for playing **Fanorona**, the traditional Madagascar board game. It is structured like a small chess engine (bitboards, magic-bitboard move generation, negamax alpha-beta search, transposition table) applied to Fanorona's rules instead of chess. Comments and identifiers throughout the code are in French/Malagasy (Fanorona terminology — see "Domain vocabulary" below).

This repository is **platform-independent**: it previously targeted Android (via an `Android.mk`/NDK build and `<android/log.h>` calls), but that dependency has been removed — logging now goes through the portable `ALOG` macro in [log.h](log.h) (writes to `stderr`).

The engine itself (`Search`/`Fanorona`/`Tt`/...) is still meant to be embeddable into any host application, but this repo now also ships its own minimal desktop front end: a text protocol modeled on chess's **UCI**, called **UFI** ("Fanorona UCI") to avoid confusion, that drives the engine over stdin/stdout — see "The UFI protocol" below.

## Build

Build with **CMake** ([CMakeLists.txt](CMakeLists.txt)), which produces a single executable, `akalana_ufi`:

```
cmake -B build && cmake --build build
```

This compiles the whole engine plus the UFI front end (`bitboard.cpp evaluate.cpp fanorona.cpp movegen.cpp movepicker.cpp notation.cpp search.cpp tt.cpp uci.cpp main.cpp`) into one binary. Run it and type commands on stdin (see below), or pipe them in:

```
echo -e "ufi\nposition startpos\ngo depth 6" | ./build/akalana_ufi
```

Notes:
- `bitboard.h`'s `bitCount`/`lsb`/`msb`/`reverseBits` helpers use GCC/Clang builtins (`__builtin_popcountll`, `__builtin_ctzll`, `__builtin_clzll`, `__builtin_bswap64`) — **build with GCC or Clang, not MSVC** (`cl.exe` does not understand these). `-DIS_64BIT -DUSE_POPCNT` from the old Android build are no longer needed; nothing in the current code depends on them.
- Builds and runs with MSYS2/MinGW-w64 GCC on Windows (statically linked via `-static -static-libgcc -static-libstdc++` in `CMakeLists.txt` so the exe doesn't depend on `libgcc_s_seh-1.dll`/`libstdc++-6.dll`/`libwinpthread-1.dll` at runtime). `std::chrono::high_resolution_clock` is a `system_clock` alias on libstdc++ (not `steady_clock`, unlike some other standard libraries) — `search.h`/`search.cpp` use `std::chrono::steady_clock` explicitly for this reason.
- There is no test suite, linter config, or CI in this repo.

**Magic-bitboard init is mandatory before using `Fanorona`/`Search`/`MovePicker` for anything beyond the most trivial position.** `bitboard.h`'s `MOVABLE_BITBOARD`/`MAGIC_ATTACKS`/`ATTACKS_BLOCKERS` (and the rest of the magic-bitboard tables) are plain global arrays — zero-filled until `initMobableBitboard()` + `generateAllOccupations()` + `initAttack()` are called once. `UCI::UCI()` does this before anything else touches `fanorona`/`search`. Skipping it doesn't crash: it silently makes percute-captures-past-a-blocker (`Fanorona::removedPieces<MODE_RIATRA>`) and the "can this piece still capture" check (`Fanorona::checkCurrentPieceCanMove`, used inside `moveSelectedPiece` to decide whether to auto-close a chain) return wrong answers — the worst kind of bug, since simple no-blocker positions still work fine. Any other embedder of this engine must call the same three functions once at startup, exactly like Stockfish's own `Bitboards::init()`.

## The UFI protocol

A minimal, chess-UCI-inspired command set, implemented in [uci.h](uci.h)/[uci.cpp](uci.cpp) (class `UCI`) and [main.cpp](main.cpp). Responses go to stdout; errors/diagnostics go to stderr, wrapped in ANSI SGR red (`ANSI_RED`/`ANSI_RESET`, anonymous-namespace constants in `uci.cpp`) — a terminal that doesn't interpret ANSI shows the raw escape codes instead, same caveat as `d`'s coloring below. Commands (V1, intentionally not the full UCI set — see below):

| Command | Behavior |
|---|---|
| `ufi` | Prints `id name`/`id author` then `fucok` (the `uciok` equivalent). |
| `isready` | Prints `readyok`. |
| `ucinewgame` | Resets the board to the start position and clears the `Tt`. |
| `position startpos [moves ...]` | Resets to the start position, then replays each move token. |
| `position fen <blackBitboard> <whiteBitboard> <b\|w> [moves ...]` | Loads an arbitrary position. **Not a real FEN** — Fanorona has no standard notation — this is 3 raw tokens: the black and white `Bitboard`s (decimal or `0x`-prefixed hex, per `std::stoull(..., 0)`) and whose turn it is. Only the piece placement and side to move are set; `GameMode`/Vela-loser state stay at their `Fanorona()` defaults. |
| `go [movetime N] [depth N] [run]` | Runs `Search::evaluate` on a background thread. Prints one progress line per completed iterative-deepening depth via `Search::iterationListener` (see below), then a final line once `evaluate()` returns (which may differ slightly: random tie-break among top-scored moves, see below). Both use the same format: `bestmove <iteration> <nodes> <elapsedMs> <moves>` (`<nodes>` is `Search::nodesCount` at that point in the search). `movetime` (ms) resets to unlimited on every `go` unless given; `depth` (`Search::level`) persists across `go` calls like a sticky option. `run` is a one-shot flag (not sticky): once `evaluate()` returns, its result is immediately applied to `fanorona` via `applySession()` — the same interactive `setSelectedPiecePosition`/`moveSelectedPiece`/`closeMovementsSession` path as `move` — instead of only being reported, and a `gameover black`/`gameover white` line follows automatically if that ends the game (see below). |
| `stop` | Signals the running search to stop and waits for `bestmove` to be printed. |
| `setoption name mode value riatra\|vela` | Calls `Fanorona::setMode` — for testing the Vela endgame rule directly. |
| `setoption name first value black\|white` | Calls `Fanorona::setFirstPlayerBlack` — chooses who plays first. Also sets whose turn it is *right now* to the same value, since `setFirstPlayerBlack` updates `currentPlayerBlack` too. |
| `setoption name stime value <ms>` | Calls `Search::setMaxEvaluationTime` directly, without starting a search — presets the limit a later bare `go` (no `time` token) would otherwise not have. See the cursor-mode section below for the catch: `go` always resets this to unlimited unless *that* `go` call itself passes `time`, so this preset alone currently has no effect on a plain `go`/`go run`/`i`/`r`. |
| `setoption name sdepth value <n>` | Calls `Search::setLevel` (same 1..16 clamp as `go`'s `depth` token) directly, without starting a search — presets the depth a later bare `go` would use. Unlike `stime`, this one actually works as a persistent preset, since `go` only touches the depth when its own `depth` token is given. |
| `d` | Non-standard (borrowed from Stockfish's own debug command): prints `Fanorona::toString(true, movablePiecesBitboard(fanorona))` — a grid with column headers `1`-`9` and row headers `A`-`E` (same notation as `move`, see below), one space-separated character per point: `B`/`W` for a black/white piece (blue/yellow via ANSI SGR codes — a terminal that doesn't interpret them will show the raw escape sequences), `*` for an empty LAKA point (8-direction), `+` for an empty FOINA point (4-direction). Pieces with at least one legal move (same `MovePicker`-accumulated bitboard as `movable`, see below) blink (ANSI SGR 5). Read-only, safe to call while a search is running. |
| `display live` / `display classic` | Non-standard: toggles a live, non-scrolling terminal display — see "Live display mode" below. `live` is actually the default (enabled at startup); `classic` restores plain scrolling output. |
| `help` / `?` | Non-standard: prints a summary of every command below, for manual/interactive use (`UCI::cmdHelp`). |
| `quit` | Stops any running search and exits the loop. |

Deliberately **not** implemented (no infrastructure for them, or out of scope for V1): `ponderhit`, `debug`, `register`, real UCI-style pondering. `startPondering`/`ponderEvaluate` in `Search` still just run synchronously (see below).

### Interactive commands (`move`)

`position startpos moves ...` (above) replays whole, already-legal `PieceMoveSession`s found via `movegen::generate()` — good for loading game history in one shot. `move` instead mirrors `Fanorona`'s own **interactive**, one-step-at-a-time API (`setSelectedPiecePosition` / `moveSelectedPiece` / `closeMovementsSession`) directly, the way a UI driving a human player would use it — piece-by-piece, direction-by-direction, with each step validated against `MovePicker` before being applied (mirroring the `movablePieces()`/`movableVectors()` JNI-bridge-style helpers this engine was originally paired with). Both ways of moving operate on the same `fanorona` and can be freely mixed.

`move` takes one or more sub-commands, chainable on one line or split across several `move ...` lines — the state (selected piece, open capture session) lives in `fanorona` between calls either way:

| Sub-command | Behavior |
|---|---|
| `from <square>` | Validates (via `MovePicker`, like `movablePieces()`) that the piece at `<square>` has at least one legal move — this also enforces the mandatory-capture rule, since `MovePicker` excludes non-capturing pieces whenever some piece can capture — then calls `Fanorona::setSelectedPiecePosition`. Fails if a movement session is already open, or the piece can't move. Replies `selectok` or an error on stderr. |
| `to <square> [p\|a]` | Derives the `Vector` from the selected piece's position to `<square>` (adjacent squares only), then calls `Fanorona::moveSelectedPiece`. The trailing `p`/`a` is **optional**: usually only one of percute/aspire is legal for a given vector, so it's auto-detected via `MovePicker` (like `movableVectors()`); if a position genuinely allows *both* for the same square (a real Fanorona rule — the player must choose which pieces to eliminate), an explicit letter is required and the command errors out asking for one instead of guessing. Replies `removed <squares>` (or `removed none`), then `move stop` if that capture ended the chain (`Fanorona::moveSelectedPiece` auto-closed it because no more captures are possible), then `gameover black`/`gameover white` (and stops processing the rest of the line) if that also ended the game. |
| `percute <square>` (alias `> <square>`) / `aspire <square>` (alias `< <square>`) | Exact synonyms for `to <square> p` / `to <square> a` — the capture type is spelled out (or symbolized) instead of abbreviated to a trailing letter, so it never hits the auto-detect/ambiguity path. |
| `stop` | Calls `Fanorona::closeMovementsSession()` — forces the end of the current capture chain even if further captures were still possible. Replies `move stop` only if a session was actually open (its return value); silent otherwise. Then `gameover black`/`gameover white` (and stops processing the rest of the line) if that ended the game. |
| `check <square> [p\|a]` | Preview only (formerly the standalone `removedpieces` command), does **not** move anything: derives the `Vector` the same way as `to`, then reports `Fanorona::removedPieces(vector, percute)` for the currently selected piece. Unlike `to`/`percute`/`aspire`, **not** validated against `MovePicker` — it will happily report what a given direction/capture-type would remove even off the legal path, so a UI can probe several directions before committing one via `to`/`percute`/`aspire`. The letter is optional here too, but defaults to **aspire** (`false`) when omitted, rather than being auto-detected. |

Example: `move from A1 to B2 to C3 stop` is equivalent to sending `move from A1`, `move to B2`, `move to C3`, `move stop` as four separate lines; `move from A1 percute B2 aspire C3 stop` and `move from A1 > B2 < C3 stop` are the same move spelled out explicitly. An unknown sub-command, or any failure (bad square, illegal move, ambiguous percute/aspire without a letter), aborts the rest of that `move` line — sub-commands already applied before the failure stay applied.

`move` calls `stopAndJoin()` once at the top, for every sub-command including `check` (harmless if no search is running) — simpler than special-casing the one read-only sub-command among several stateful ones.

### Automatic game-over announcement

Whenever `move` (`to`/`percute`/`aspire`/`stop`) or `go run` (see below) leaves the game over, a `gameover black`/`gameover white` line is printed automatically (`announceGameOverIfNeeded()`, an anonymous-namespace helper in `uci.cpp`) — no need to poll for it separately. It maps `Fanorona::winner()`'s raw boolean to a color under the same assumption `Search::search` relies on: `winner()` compared directly against `getCurrentPlayerBlack()` only makes sense if `winner()` itself follows the same "true = black" convention as every other `...Black`-suffixed boolean in `Fanorona` — so `winner() == true` prints `black`, `false` prints `white`.

### Live display mode

`display live`/`display classic` switch between two ways of rendering everything written to `std::cout`/`std::cerr`, implemented by `LiveDisplayStreambuf` (file-scope, not anonymous-namespace, class in `uci.cpp` — `uci.h` only forward-declares it since `UCI` just holds a pointer):

- **classic** (default): normal scrolling terminal output, exactly the historical behavior.
- **live**: `UCI::cmdDisplay`/`UCI::enableLiveDisplay` swap `std::cout`/`std::cerr`'s `rdbuf()` for a `LiveDisplayStreambuf` instance (constructed by default at startup — `UCI::UCI()` calls `enableLiveDisplay()` itself, so live is the actual default, not `classic`). That streambuf buffers characters until a `'\n'`, then clears the screen (`\x1B[2J\x1B[H`) and redraws `fanorona.toString(true, movablePiecesBitboard(fanorona) | movablePositionsBitboard(fanorona), cursor)` (always current, since it re-renders at redraw time, not from a cached snapshot — same movable-pieces blink as `d`, see above, plus the cursor-mode highlight described below) followed by *only that last line* — so the board stays pinned at the top and each new line of output replaces the previous one instead of scrolling. `UCI::loop()` also calls `clearLastOutput()` right after reading each line of input, before dispatching it, clearing the previous response so the board is shown alone for a moment between input and output — matching the "erase after new output, and after new input" behavior that was asked for. Since `movablePiecesBitboard`/`movablePositionsBitboard` (anonymous-namespace helpers) are defined further down in `uci.cpp` than `LiveDisplayStreambuf`, they're forward-declared right after the includes for this call to see them.

Two things worth knowing if you touch this:
- Because every `'\n'`-terminated write is treated as its own "output" to display, a multi-line response (`help`, or `d` itself, whose own multi-line board briefly flashes line-by-line under the *pinned* board before settling on just its last row) ends up showing only its *last* line once redraws settle, not the whole response. This is a deliberate reading of "replace the previous one on every new output," not a bug — ask if per-command batching (show everything a command printed, not just its last line) is wanted instead.
- `LiveDisplayStreambuf::redraw()` must never write through `std::cout`/`std::cerr` (which is itself, while live mode is active) — that would re-enter `overflow()` on the same object while its own mutex is already held. It writes directly via `std::fwrite`/`std::fflush(stdout)` instead, bypassing the C++ stream layer entirely. The mutex itself exists because the search thread launched by `go` writes to `std::cout` too (`bestmove` progress lines) — without it, the multi-part "clear + redraw" sequence could interleave garbled between the search thread and the main thread. `UCI::cmdDisplay` also calls `stopAndJoin()` before touching the streambuf wiring at all (entering *or* leaving live mode), for the same reason `cmdPosition`/`cmdSetOption` do — swapping/deleting the streambuf while that thread might still be mid-write would be a use-after-free.

#### Cursor mode (interactive, live-only)

From a real interactive terminal, Tab toggles a "cursor mode" overlay on the pinned board: arrow keys move a highlighted square (`Fanorona::toString`'s 3rd param, `cursor` — a `Bitboard`, rendered as a white ANSI background, SGR 47), Enter plays it (`move from <square>` if no piece is currently selected, `move to <square>` — percute/aspire auto-detected as usual — otherwise), `p`/`a` force `move percute`/`move aspire`, `x` sends `move stop`, `i`/`r` send `go`/`go run` (pair with `setoption name stime|sdepth value <n>` below to preset the search before pressing one of these, since neither key takes an argument), and Tab again exits back to normal command typing. This is implemented by `UCI::readLiveLine` (uci.cpp), which is used **instead of** `std::getline` only when both `liveDisplay` is on and stdin is a real console (`_isatty(_fileno(stdin))`, checked once at the top of `UCI::loop()`) — a redirected/piped stdin (scripts, tests) always falls back to plain `std::getline`, unaffected by any of this.

Outside cursor mode, `readLiveLine` still reimplements a terminal's normal line editing itself (since it's reading one keystroke at a time via `_getch()`, not delegating to the console's own cooked/canonical mode — see below): Up/Down browse `UCI::commandHistory` (every non-empty line submitted this way, oldest first; browsing saves the in-progress line so Down past the newest history entry restores it, like a shell), and Left/Right move an in-line edit cursor (`cursorInLine`, local to each `readLiveLine` call) so characters/backspace apply at that position instead of always at the end. `setoption name stime|sdepth value <n>` themselves have nothing to do with cursor mode — they just call `Search::setMaxEvaluationTime`/`setLevel` directly (same clamping as `go`'s own `depth` token) without starting a search, as a way to preset those before a later bare `go` (typed normally, or via `i`/`r`) — note `cmdGo` unconditionally resets the time limit to unlimited at the top of every call regardless of any prior `stime`, so **`stime` has no effect unless that particular `go` also passes its own `time` token** (this wasn't changed, since `go` itself was intentionally left untouched); `sdepth` doesn't have this problem since `go` only touches the depth when its own `depth` token is given.

- **Why raw per-keystroke reads at all**: detecting Tab *before* Enter (so it can toggle a mode instead of being typed into the line) requires reading the terminal in non-canonical/raw mode for the entire live session, not just while in cursor mode — there's no reliable way to "peek" for Tab under `std::getline`'s canonical/cooked mode, and Windows consoles aren't guaranteed to even deliver a raw Tab byte through cooked-mode `ReadConsole` unmolested (some configurations intercept it for filename completion). `readLiveLine` therefore reimplements line accumulation itself once live+interactive: it reads via `_getch()` (`<conio.h>`, Windows-only — the only non-portable code in this file) one keystroke at a time, manually echoing printable characters and handling backspace, since `_getch()` doesn't echo. Arrow keys arrive as a two-`_getch()`-call sequence (a `0`/`0xE0` prefix byte, then 72/80/75/77 for up/down/left/right) — the classic Windows CRT convention.
- **Why cursor-mode key presses are turned into synthesized command strings** (e.g. pressing Enter sets `line = "move from " + squareToString(cursorPosition)`) **rather than calling `Fanorona`/`MovePicker` directly**: this reuses `cmdMove`'s existing validation and error reporting (illegal square, no legal move, ambiguous percute/aspire, etc.) for free — cursor mode is just an alternate way of *producing* a command line, not a parallel implementation of move legality.
- **Why the cursor position persists across cursor-mode toggles**: `UCI::cursorPosition` is a `UCI` member (not reset on exit), satisfying "restore the last position, or A1 the very first time" — only `LiveDisplayStreambuf`'s own `cursor` member (the transient highlight, updated via `refreshWithCursor`) is cleared to 0 when leaving cursor mode, so the highlight itself disappears from the board without forgetting where it was.
- Moving the cursor off the board is a no-op rather than wrapping around: `movePosition` (bit-shift based, see "Architecture" below) can shift a position into the dead padding bits or out of the 64-bit range entirely at an edge, so `moveCursor` only accepts the result if `next & FRAME` is still nonzero.
- The history/in-line-editing behavior (Up/Down/Left/Right outside cursor mode) exists purely because `_getch()`-based raw reading (needed for Tab detection, see above) forfeits the console's own cooked-mode line editing along with it — a plain terminal would have given this for free. `readLiveLine` moves the terminal's own cursor and reflows text via inline ANSI codes (`\x1B[K` erase-to-end-of-line, `\x1B[C`/`\x1B[D` move right/left) rather than clearing/redrawing the whole board, since only the in-progress input line (not the pinned board above it) needs to change as the user edits.

### Read-only query commands

All of these are pure reads (no `stopAndJoin()`, same reasoning as `d`):

| Command | Behavior |
|---|---|
| `movable` | `movable <squares>` — every piece (of whichever side `MovePicker` currently considers, see above) with at least one legal move; same technique as the `movablePieces()` example. |
| `selected ...` | Queries about the *currently selected* piece, with 4 sub-commands — chainable on one line (`selected to from moving position`) or sent separately, same pattern as `move`. Guarded up front by `Fanorona::getSelectedPieceCurrentPosition()`: if that's 0 — no piece has been selected yet via `move from <square>` — the whole command errors out on stderr instead of dispatching sub-commands. |

`selected` sub-commands:

| Sub-command | Behavior |
|---|---|
| `to` | `to <squares>` — destination squares the selected piece can move to (`MovePicker` filtered by `piecePosition == getSelectedPieceCurrentPosition()`, then `movePosition(selected, vector)` per match); same technique as `movableVectors()`, but reporting destinations instead of vector/percute pairs. Replaces the old standalone `movablepositions`. |
| `from` | `from <squares>` — `Fanorona::getTraveledPositions()`: squares the piece mid-chain has already passed through this turn. Replaces the old standalone `traveledpositions`. |
| `moving` | `moving true\|false` — `Fanorona::isMovementSessionOpened()`: is a capture chain currently in progress (equivalently: can the selected piece still be moved without re-selecting). Replaces the old standalone `sessionopened`. |
| `position` | `position <square>` (or `position none` if nothing is selected) — `Fanorona::getSelectedPieceCurrentPosition()`. |

**Move notation** (implemented in [notation.h](notation.h)/[notation.cpp](notation.cpp)) has to represent a whole capture chain, not just a from/to square:

```
<origin><dest_1><letter_1><dest_2><letter_2>...
```
- A square is `<row A-E><column 1-9>` (`x=0..4` → `A..E`, `y=0..8` → `1..9`).
- `letter` (the trailing capture-type marker, not to be confused with the row letter inside a square) is `p` (percute/push capture), `a` (aspire/pull capture), or `n` (no capture — only ever appears alone, since a non-capturing move is always exactly one step; see `Fanorona`/movegen's mandatory-capture rule).
- Examples: `A1B1n` (plain move), `A1B1p` (one percute capture), `A1B1pC3a` (percute then aspire, i.e. voluntarily stopping a 2-step capture chain after 2 captures).

`moveToString()` is pure geometry (replays `PieceMoveSession::moves[]`'s vectors via `movePosition`, no board state needed). `findMoveByString()` deliberately does **not** re-implement Fanorona's capture rules from the text: it calls the existing `movegen::generate()` for the current position, formats every legal `PieceMoveSession` with `moveToString()`, and returns whichever one matches — the single source of truth for "what's a legal move" stays in `movegen.cpp`/`fanorona.h`.

`moveToDisplayString()` (also in [notation.h](notation.h)/[notation.cpp](notation.cpp)) is a second, purely cosmetic rendering of the same `PieceMoveSession`, used only for `go`'s `bestmove` output — never parsed back, unlike `moveToString()`: `<origin>[ >|< <square>]...` (`>` percute, `<` aspire, symbol omitted for a single non-capturing step), e.g. `A1 < A2 > B2 > C3`.

### Threading model

`Search::evaluate()` itself is still synchronous/single-threaded (see `search.cpp`'s architecture notes below) — `UCI::cmdGo` runs it on its own `std::thread` so the main loop can keep reading stdin and react to `stop`. `Search::searchStoped` was changed from `bool` to `std::atomic<bool>` specifically to make `Search::stopSearching()` (already public, previously only self-called) safe to call cross-thread. `UCI::stopAndJoin()` is called at the top of every command that touches the shared `fanorona`/`search` state (`position`, `go`, `ucinewgame`, `setoption`, `quit`) to guarantee at most one search runs at a time and no command mutates state a background search thread is still reading.

`Search::iterationListener` (a `std::function`, set via `Search::setIterationListener`) is invoked synchronously inside `Search::evaluate()`'s iterative-deepening loop, right after each completed depth's move list is sorted — i.e. from the search thread, not the main thread. `UCI::UCI()` registers one that prints the `bestmove <iteration> <nodes> <ms> <moves>` progress lines described above (`<nodes>` is `Search::nodesCount` at that point, not reset between iterations). It is **not** called for an iteration interrupted by `stop`/`movetime` (the loop `break`s before reaching the sort in that case), nor does it reflect the final random tie-break `Search::evaluate()` applies after the loop — the actual chosen move (once `evaluate()` returns in `cmdGo`) can differ from the last progress line. Because it runs on the search thread while the main thread can still print for read-only commands (`d`, `selected`, `movable`, `check`) while a search is in progress, concurrent `std::cout` writes from both threads can in principle interleave — a pre-existing, low-stakes issue for this manual-testing protocol, not addressed with locking.

## Architecture

The board is a 9×5 grid of 45 points, packed into a 64-bit `Bitboard` using an **11-column stride per rank** (`p(x, y) = 1 << (11*x + y + 1)`): each rank uses 11 bits instead of 9, with a dead bit on each end. This padding lets `movePosition`/`movePositionBack` implement all 8 directions as plain bit shifts (`Vector` is just a shift amount, e.g. `RIGHT = 1`, `BOTTOM = 11`) without a move wrapping around into the next rank. `FRAME` is the mask of the 45 real points.

Fanorona's board alternates between "strong" intersections with 8 possible move directions and "weak" ones with only 4:
- `LAKA` — strong points (diagonal lines exist), use `LAKA_VECTORS` (8 directions).
- `FOINA` — weak points, use `FOINA_VECTORS` (4 orthogonal directions only).

Named board-zone bitmasks (`LAKAMANDRY`, `LAKAMANGA`, `VOHITRA`, `VOVONANA`, `ZARAN_DAKA`, `LOHALAKA`, `LOHAMANDRY`, `LOHAMANGANY`, `ANKELIKA`, `LAKAKELY`, `CORNER`, `BORDER`, `SEMI_CENTER`, `CENTER`, ...) in [bitboard.h](bitboard.h) are precomputed regions of the board used purely for positional evaluation weighting in `Evaluate`.

### Per-file responsibilities

- **[log.h](log.h)** — portable stand-in for the old `<android/log.h>` dependency: defines `LOG_TAG` and an `ALOG(...)` macro that prints to `stderr`. Included by `search.cpp` and `evaluate.cpp` for diagnostic tracing.
- **[type.h](type.h)** — core typedefs: `Bitboard` (`uint64_t`), `Vector` (`int`, a bit-shift amount encoding a direction), `GameMode` (`MODE_RIATRA` / `MODE_VELA` — the two Fanorona rule variants), `TTEntryType`, score constants (`MAX_SCORE`, `MIN_SCORE`, `TIME_ELAPSED_SCORE`).
- **[bitboard.h](bitboard.h) / [bitboard.cpp](bitboard.cpp)** — board geometry (rank/file/zone masks), bit manipulation helpers (`lsb`, `msb`, `bitCount`, `poplsb`), and a **magic-bitboard-style precomputed attack table** (`MOVABLE_BITBOARD`, `OCCUPATIONS`, `ATTACKS`, `MAGIC_ATTACKS`, `MAGIC_ATTACKS_NUMBERS`, `ATTACKS_BLOCKERS`, generated via `generateMagic`/`generateAllOccupations`/`initAttack`) used to quickly compute, for a piece at a given point, which squares it could capture along a line.
- **[fanorona.h](fanorona.h) / [fanorona.cpp](fanorona.cpp)** — the `Fanorona` class: game state (`blackBitboard`, `whiteBitboard`, `emptyBitboard`), whose turn it is, and the state of an in-progress **capture chain** (`traveledPositions`, `selectedPieceCurrentPosition`, `lastVector`) — a single Fanorona turn can be a sequence of captures by one piece, which is why session state exists separately from a single move. Key rule concepts:
  - **percute** (push capture) vs **aspire** (pull/approach capture) — the two capture directions, implemented via `removedPieces<MODE_RIATRA>` / `removedPieces<MODE_VELA>` template specializations.
  - `MODE_RIATRA` vs `MODE_VELA`: Vela is a special endgame rule that kicks in once a side is reduced to ≤5 pieces (`getVela()`), changing capture behavior.
  - `moveSelectedPiece` / `undoMove` mutate state in place — the search does make/unmake on a single `Fanorona` instance rather than copying per node.
- **[move.h](move.h)** — `Move` (one capture step: vector + percute/aspire), `PieceMove` (a move for a specific piece), `PieceMoveSession`/`PieceMoveSessionBack` (a full move for the search: origin, final landing square, cumulative captured pieces, and the list of individual `Move` steps in the chain — this is the unit the move generator and search operate on, not a single `Move`).
- **[movegen.h](movegen.h) / [movegen.cpp](movegen.cpp)** — `generate()` expands all legal `PieceMoveSession`s (including full multi-capture chains) into a caller-provided buffer, insertion-sorted by capture count for move ordering; `uniqueMovableCatchingPiece()` detects forced-capture situations used by `Search::checkUniqueMovableCatchingPiece`.
- **[movepicker.h](movepicker.h) / [movepicker.cpp](movepicker.cpp)** — `MovePicker`, an incremental (pull-based) iterator over single-step `PieceMove`s (piece + vector + percute) for the *current* selection state, respecting the mandatory-capture rule and (if a capture chain is already open) `traveledPositions`/`lastVector`. Used by `uci.cpp`'s interactive commands to validate one step at a time, as an alternative to `movegen`'s exhaustive whole-session generation.
- **[evaluate.h](evaluate.h) / [evaluate.cpp](evaluate.cpp)** — `Evaluate::evaluateScene()` is a large handcrafted static evaluation combining: material, a positional square table (`POSITIONS_SCORES`), mobility, threatened/blocked-piece counts per board zone (border/corner/semi-center/center), and an "approach" heuristic (`APPROCHE_SCORES`/`APPROCHE_DISTANCES_SCORES`) that scores the average distance between the two sides' pieces — used to make the losing/outnumbered side flee and the stronger side give chase. Weighting depends on `GamePhase` (`BEGIN_GAME` / `MIDDLE_GAME` / `END_GAME`), set by `Search::evaluate` based on remaining piece count.
- **[search.h](search.h) / [search.cpp](search.cpp)** — `Search::search()` is negamax alpha-beta with: a transposition table lookup/store (via `Tt`), iterative deepening with aspiration windows (`Search::evaluate`), internal iterative deepening for depth ≥ 5, late move reductions in `MODE_VELA` positions, and time management done by extrapolating nodes-per-microsecond (`adjustMaxNodesToExplore`) rather than checking the clock every node. `perft()` exists for move generator validation. Pondering (`startPondering`/`ponderEvaluate`) currently runs synchronously — the `std::thread` plumbing is present but commented out. `searchStoped` is `std::atomic<bool>` (not plain `bool`) specifically so `stopSearching()` can be called from a different thread than the one running `evaluate()` — see "Threading model" above. `iterationListener` (`std::function`, set via `setIterationListener`) fires once per completed iterative-deepening depth — see "Threading model" above for exactly when/where.
- **[tt.h](tt.h) / [tt.cpp](tt.cpp)** — `Tt`, a custom transposition table. It is **not** a fixed-size hash table like typical chess engines: it's an array (indexed by Vela-state/turn/depth) of dynamically-allocated `std::map<Bitboard, std::map<Bitboard, TTEntry>>[]` buckets (bucketed further by an XOR-folded hash of the black bitboard), so it grows unboundedly until `Tt::clear()` is called.
- **[notation.h](notation.h) / [notation.cpp](notation.cpp)** — text notation for Fanorona moves, and the bridge between that text and `movegen`/`Fanorona`; see "The UFI protocol" above for the format and design rationale.
- **[uci.h](uci.h) / [uci.cpp](uci.cpp)** — the `UCI` class: the UFI command loop, one `Fanorona` + one `Search` + one `Tt` owned together, background-thread search launch/stop; see "The UFI protocol" above.
- **[main.cpp](main.cpp)** — desktop entry point: constructs a `UCI` and runs its loop. This is the only `main()` in the repo.

### Data flow for a search call

`Search::evaluate(fanorona, forPonder)` → loop over iterative-deepening depths → `Search::search(depth, alpha, beta)` → `generate()` (movegen) fills a `PieceMoveSession` buffer → for each session, `fanorona.removePieces`/`addPieces`/`setCurrentPlayerBlack` (make move) → recurse into `search()` → `fanorona.undoMove` (unmake) → best move surfaced back through `Search::evaluate`, which picks randomly among equally-scored top moves.

## Domain vocabulary (Fanorona/Malagasy terms used as identifiers)

- **percute** — push/collision capture (capturing by moving *into* a line of enemy pieces, removing them outward along the line of movement).
- **aspire** — pull/approach capture (capturing enemy pieces behind the piece's *starting* square, along the line opposite to movement).
- **Riatra** (`MODE_RIATRA`) vs **Vela** (`MODE_VELA`) — the two named Fanorona rule sets; Vela is a stricter variant that activates once a player is down to ≤5 pieces.
- **Laka** vs **Foina** — strong (8-direction) vs weak (4-direction) board intersections.
- Zone names (`Lakamandry`, `Lakamanga`, `Vohitra`, `Vovonana`, `Zaran-daka`, `Lohalaka`, `Lohamandry`, `Lohamangany`, `Ankelika`, `Lakakely`) are traditional named regions of the Fanorona board, used only to weight the evaluation function.
