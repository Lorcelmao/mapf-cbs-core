# mapf-cbs-core

Lõi C++17 cho bài toán Multi-Agent Path Finding (MAPF) tối ưu theo sum-of-costs: mô hình bài toán, bộ đọc benchmark MovingAI, tìm kiếm tầng thấp Space-Time A\*, tầng cao **CBS** (kèm hook chọn conflict & Bypass) và executable `mapf_solver`. Đây là module của TV1 trong bài tập lớn môn Advanced Algorithms, Chủ đề 9 (MAPF: CBS, ECBS, EECBS), được gắn vào repo chính `er1608/BTL_AA_final` dưới dạng git submodule.

Mô hình bài toán, các loại xung đột, hàm mục tiêu và định dạng dữ liệu được cố định trong [docs/mapf-spec.md](docs/mapf-spec.md). Mọi thành phần phải tuân theo tài liệu đó.

## Trạng thái

Đã hoàn thành và kiểm chứng (kèm unit test & đối chiếu độc lập với TV4 oracle/validator):

- `src/core/`: kiểu dữ liệu dùng chung (`Path`, `Constraint`, `SearchResult` tách riêng `cost` và `lower_bound`, `Deadline`), lưới 4 hướng `Grid`, bộ đọc `.map`/`.scen` MovingAI và `SolveResult` (`Solved`, `Timeout`, `NoSolution`, `ResourceLimit`, `Error`).
- `src/lowlevel/`:
  - `HeuristicTable`: khoảng cách BFS tĩnh từ mọi ô tới đích.
  - `ConstraintTable`: ràng buộc vertex và edge của một agent, `latest_time`, `goal_hold_time`.
  - `find_path`: Space-Time A\* tối ưu với heuristic consistent `max(d(v, g), goal_hold_time − t)` và gộp trạng thái sau `latest_time` nên luôn dừng kể cả khi vô nghiệm. Đã đối chiếu với `tests/reference_search.h` trên 494 instance ngẫu nhiên.
  - `build_mdd`: dựng MDD tối ưu của một agent (`O(cost · |V|)`), đối chiếu liệt kê vét cạn trên 372 instance.
- `src/cbs/`:
  - `conflict.h/.cpp`: hook `ConflictSelector` (để cắm trực tiếp `select_conflict` của TV3 khi ghép repo tổng mà không sửa `cbs.cpp`), bộ chọn mặc định `default_select_conflict` hỗ trợ `first`, `earliest`, `cardinal` (cùng thứ tự `earlier()` với TV3, dừng sớm ở xung đột `Cardinal` đầu tiên), `mdd_forces` xử lý đúng *stay-at-target* khi `t > mdd.cost()`, và đếm cặp xung đột gia tăng `O(k · T)`.
  - `high_level_heuristic.h/.cpp`: heuristic cho tầng cao, bật bằng `--heuristic cg` hoặc `--heuristic wdg` (mặc định `none`). CG dùng vertex cover nhỏ nhất của đồ thị xung đột cardinal; WDG dùng thêm trọng số là mức tăng chi phí tối thiểu của từng cặp tác tử. Cả hai dùng được với mọi chính sách chọn xung đột và không đổi SOC tối ưu.
  - `pair_cost.h/.cpp`: CBS hai tác tử tính trọng số cho WDG, có giới hạn số nút và khóa cache theo tập ràng buộc.
  - `ct_node.h`: `CTNode` chia sẻ `shared_ptr<const Path>` & cache MDD lười, destructor lặp chống tràn stack trên cây sâu, `build_constraint_table`, `satisfies_constraints`.
  - `cbs.h/.cpp`: `solve_cbs` tối ưu theo SOC với *selective replanning*, `lb_frontier` nhất quán cả khi ngắt trước pop lẫn giữa expansion, bảo đảm `runtime_s < timeout_s` khi `solved`, chặn tài nguyên `resource_limit` (`--max-nodes`, `--max-memory-mb`, bắt `std::bad_alloc`), và hook `BypassEvaluator` tùy chọn cho TV4.
- `src/app/`: executable `mapf_solver` xuất JSON (`schema_version` 1, 30 khoá cố định), file đường đi `--paths`, đo `peak_memory_bytes()` và `current_memory_bytes()`.
- `scripts/`: công cụ Python chạy benchmark theo manifest TV3 (kèm hậu kiểm độc lập bằng `tv4_cli` và resume), vẽ đồ thị E2 (`log-log`, bán log, `hl_expanded`, success rate) và tạo bảng profiling.

Chưa gắn ECBS (`--solver ecbs`): trong bản build độc lập của module này, `--solver ecbs` ghi `status: "error"` kèm `lb_independent`. ECBS (`tv2::ecbs`, TV2) được nối ở tầng repo tổng `BTL_AA_final`.

*Ghi chú phân công (V5):* thiết kế chính sách ưu tiên xung đột và thí nghiệm ablation thuộc sở hữu TV3; `default_select_conflict` là bộ mặc định giúp `mapf-cbs-core` biên dịch và kiểm chứng độc lập.

## Yêu cầu

- CMake 3.21 trở lên.
- Trình biên dịch 64-bit hỗ trợ C++17 (GCC, Clang hoặc MSVC).
- Ninja hoặc một generator khác của CMake.
- Python 3.10+ để chạy test đầu-cuối (`tests/check-solver-cli.py`) và script benchmark (`scripts/`). Chỉ `scripts/plot-agent-scaling.py` cần thêm thư viện trong `scripts/requirements.txt` (`matplotlib`, `numpy`).

Không dùng bản GCC 32-bit: tiến trình 32-bit chỉ có khoảng 2 GB bộ nhớ, không đủ cho CBS trên instance khó.

Trên Linux, cài gói `build-essential`, `cmake` và `ninja-build`; trên macOS, cài Xcode Command Line Tools rồi `brew install cmake ninja`.

### Cài trên Windows bằng MSYS2 UCRT64

1. Cài MSYS2 từ <https://www.msys2.org/> hoặc bằng `winget install MSYS2.MSYS2`. Thư mục mặc định là `C:\msys64`.
2. Mở shell **MSYS2 UCRT64** và chạy lần lượt:

   ```bash
   pacman -Syu
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
   ```

3. Để build từ PowerShell hoặc IDE, thêm `C:\msys64\ucrt64\bin` vào PATH (đặt trước mọi bản MinGW cũ):

   ```powershell
   $env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
   ```

4. Kiểm tra: `g++ -dumpmachine` phải in ra `x86_64-w64-mingw32`.

## Build và chạy test

Chạy từ thư mục gốc của repo (bật `-Wall -Wextra -Wpedantic` trên GCC/Clang, `/W4` trên MSVC):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Khi build độc lập, build type mặc định là `Release`. Trên MinGW, các file thực thi được link tĩnh (`-static`) nên chạy được mà không cần DLL compiler trên PATH. Nếu có Python 3, `ctest` chạy thêm `tests/check-solver-cli.py`.

## Dùng như submodule & hook tích hợp

Trong repo chính (`CMakeLists.txt`):

```cmake
add_subdirectory(mapf-cbs-core)
target_link_libraries(<target> PRIVATE mapf::core) # hoặc mapf_core
```

Khi được nhúng như vậy, repo này chỉ build thư viện `mapf_core` (alias `mapf::core`) và executable `mapf_solver`. Unit test và benchmark chỉ build khi build độc lập hoặc bật `-DMAPF_CORE_BUILD_TESTS=ON`.

Hai hook tùy chọn trong `mapf::CbsOptions` (`src/cbs/cbs.h`):
- `selector` (`mapf::ConflictSelector`): thay bộ chọn xung đột mặc định bằng `select_conflict` của TV3 mà không sửa `cbs.cpp`.
- `bypass` (`mapf::BypassEvaluator`): cắm `mapf::tv4::evaluate_bypass` (kết hợp `mapf::satisfies_constraints` trong `src/cbs/ct_node.h`) mà không cần patch mã nguồn.

## Chạy solver

```bash
build/mapf_solver --map tests/data/tiny.map --scen tests/data/tiny.scen --agents 3 \
  --solver cbs --conflict earliest --timeout 60 --output result.json --paths paths.txt
```

`build/mapf_solver --help` liệt kê toàn bộ tham số, gồm hai giới hạn tài nguyên tùy chọn (`0` = tắt giới hạn):
- `--max-nodes <n>`: số CT node sinh tối đa (mặc định `50000000`).
- `--max-memory-mb <mb>`: giới hạn RAM tiến trình theo MiB (mặc định `12288`).

Instance mức `k` agent lấy `k` dòng đầu của file `.scen`. Với `--solver cbs`, chỉ chấp nhận `--w 1` (CBS luôn tối ưu).

| Mã thoát | Ý nghĩa |
|---|---|
| 0 | Đã ghi file kết quả; xem khoá `status` (`solved`, `timeout`, `no_solution`, `resource_limit`, `error`, `invalid`) |
| 1 | Không nạp được map hoặc scenario; file kết quả vẫn được ghi với `status: "error"` |
| 2 | Sai tham số dòng lệnh; không ghi file kết quả |
| 3 | Không ghi được file kết quả |

File kết quả là một đối tượng JSON có `schema_version` 1 (30 khoá cố định, xem `tests/check-solver-cli.py`). Với `--paths <file>`, lời giải được ghi dạng text (`agents <k>`, rồi mỗi agent một dòng `<id> x,y x,y ...`), tương thích trực tiếp với `--paths-format tv1` của TV4 (`audit_solution.py`, `export_planviz.py`).

## Benchmark, E2 scaling & profiling

Tải bộ MovingAI gốc (`random-32-32-20`, `maze-32-32-2`, `warehouse-10-20-10-2-1` + `scen-random`/`scen-even`) ra ngoài repo, sau đó chạy:

```bash
# Chế độ A (throughput batch, có resume và hậu kiểm độc lập bằng tv4_cli)
python scripts/run-cbs-benchmark.py \
  --manifest <path>/manifest_test.csv --solvers <path>/solvers_ablation.json \
  --exe build/mapf_solver --maps-dir <movingai>/mapf-map --scen-dir <movingai> \
  --tv4-cli <path>/tv4_cli --timeout 60 --workers 6 --max-memory-mb 4096 \
  --out <results>/cbs_test_mode_a.jsonl

# Chế độ B (controlled runtime, 1 tiến trình, xen kẽ solver)
python scripts/run-cbs-benchmark.py \
  --manifest <path>/manifest_test.csv --solvers <path>/solvers_ablation.json \
  --exe build/mapf_solver --maps-dir <movingai>/mapf-map --scen-dir <movingai> \
  --tv4-cli <path>/tv4_cli --timeout 60 --mode controlled \
  --out <results>/cbs_test_mode_b.jsonl

# Vẽ đồ thị E2 (tách bạch Chế độ A/B) và lập bảng profiling
python scripts/plot-agent-scaling.py --mode-a <results>/cbs_test_mode_a.jsonl \
  --mode-b <results>/cbs_test_mode_b.jsonl --out-dir <results>/figures
python scripts/make-profiling-table.py --input <results>/cbs_test_mode_b.jsonl \
  --out-dir <results>/figures
```

File `.jsonl` xuất ra khớp trực tiếp định dạng runner của TV3 (`results_schema.py`, `summarize.py`, `ablation_report.py`, `export_tv4_csv.py`).

### Dữ liệu đo

Dữ liệu của thí nghiệm ba chính sách và phần mở rộng CG, WDG, cùng cách lập lại bảng và hình, nằm ở [`results/cg-wdg/`](results/cg-wdg/README.md).

### Đo tốc độ tầng thấp

```bash
cmake --build build --target bench_lowlevel
```

## Cấu trúc thư mục

| Đường dẫn | Nội dung |
|---|---|
| `docs/mapf-spec.md` | Đặc tả mô hình MAPF |
| `src/core/` | Kiểu dữ liệu dùng chung, lưới, bộ đọc instance, `SolveResult` |
| `src/lowlevel/` | Bảng heuristic, bảng ràng buộc, Space-Time A\*, MDD |
| `src/cbs/` | `ConflictSelector` + `mdd_forces`, heuristic CG/WDG, `CTNode`, `solve_cbs` |
| `src/app/` | Executable `mapf_solver`: tham số dòng lệnh, ghi JSON, đo RAM đỉnh & hiện tại |
| `scripts/` | Runner có hậu kiểm `tv4_cli`, script vẽ đồ thị E2, bảng profiling và phân tích CG/WDG |
| `results/cg-wdg/` | Kết quả đo trên 450 instance của ba chính sách chọn xung đột và của CG, WDG |
| `bao_cao/TV1/` | Báo cáo phần TV1 (LaTeX, PDF) |
| `bench/` | Đo tốc độ tầng thấp |
| `tests/` | Unit test (kèm regression oracle TV4), bộ tìm kiếm tham chiếu, test đầu-cuối CLI |
| `third_party/doctest/` | Thư viện unit test (`v2.5.3`, MIT) |

Quy ước: file C++ dùng `snake_case` trong namespace `mapf`, include tính từ `src/`; script Python dùng `kebab-case`.

## Môi trường đã kiểm tra

| Hệ điều hành | CPU / RAM | Compiler | CMake | Generator |
|---|---|---|---|---|
| Windows 11 | Intel Core i7-12700H (14 cores / 20 threads), 32 GB RAM | GCC 16.2.0, MSYS2 UCRT64 (`x86_64-w64-mingw32`) | 4.4.5 | Ninja 1.13.2 |

## Thư viện & dữ liệu bên ngoài

- **doctest 2.5.3** (MIT, <https://github.com/doctest/doctest>): bản sao nguyên vẹn trong `third_party/doctest/`. Lõi thuật toán hoàn toàn tự viết.
- **MovingAI MAPF** (<https://movingai.com/benchmarks/mapf/index.html>): `tests/data/movingai/` chỉ chứa `random-32-32-20.map` và `random-32-32-20-random-1.scen` cho unit test và `bench_lowlevel`. Các bản đồ và scenario dùng cho benchmark chính không commit vào repo.
