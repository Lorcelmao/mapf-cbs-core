# Kết quả đo heuristic CG và WDG

Dữ liệu của phần mở rộng trong [báo cáo TV1](../../bao_cao/TV1/README.md). Ba phiên bản được so sánh là CBS với Cardinal-first, cùng phiên bản đó khi thêm CG và khi thêm WDG. Solver được biên dịch từ commit `0637fcf`.

| File | Nội dung |
|---|---|
| `solvers.json` | Cấu hình của ba phiên bản |
| `mode_a.jsonl` | Đợt song song: 450 instance × 3 phiên bản, 6 tiến trình, 4.096 MiB. Dùng cho số instance giải được, số nút CT và peak RAM |
| `mode_b.jsonl` | Đợt tuần tự: scenario random 1-5, 270 cấu hình |
| `timing-pcore.jsonl` | Đo lại runtime trên P-core: 77 instance × 3 phiên bản × 3 lần |
| `policies_mode_b.jsonl` | Đợt tuần tự của thí nghiệm First, Earliest và Cardinal-first, dùng để đối chiếu |

Mỗi dòng trong file `.jsonl` là một lần chạy. Đường dẫn tuyệt đối và tên máy đã được thay bằng đường dẫn tương đối và `tv1-i7-12700H`, các trường còn lại giữ nguyên.

## Lập lại bảng và hình

Cần Python 3.10 trở lên, `scipy` và `matplotlib`. Chạy từ thư mục gốc của repo:

```bash
python scripts/analyze-heuristic-benchmark.py results/cg-wdg/mode_a.jsonl results/cg-wdg/policies_mode_b.jsonl
python scripts/summarize-heuristic-runtime.py results/cg-wdg/timing-pcore.jsonl
python scripts/print-heuristic-report-numbers.py results/cg-wdg
python scripts/plot-heuristic-expansions.py results/cg-wdg/mode_a.jsonl <thư mục xuất hình>
```

## Đo lại từ đầu

Hai đợt đầu dùng `scripts/run-cbs-benchmark.py` với `--solvers results/cg-wdg/solvers.json`, các tham số khác như trong README ở thư mục gốc. Manifest là `manifest_test.csv` của TV3, còn `tv4_cli` là chương trình kiểm tra độc lập của TV4.

Đợt đo trên P-core chỉ chạy trên Windows và cố định tiến trình vào các CPU logic 0-11 của i7-12700H. Script cần được chạy từ thư mục chứa `mapf_solver.exe` và `movingai/`:

```bash
python <repo>/scripts/measure-heuristic-runtime.py <repo>/results/cg-wdg/mode_b.jsonl timing-pcore.jsonl 3
```
