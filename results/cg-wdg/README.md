# Kết quả đo của lõi CBS

Dữ liệu của hai thí nghiệm trong [báo cáo TV1](../../bao_cao/TV1/README.md): so sánh ba chính sách chọn xung đột First, Earliest, Cardinal-first và phần mở rộng CG, WDG.

Trong thí nghiệm mở rộng, ba phiên bản được so sánh là CBS với Cardinal-first, cùng phiên bản đó khi thêm CG và khi thêm WDG. Solver được biên dịch từ commit `0637fcf`. Thí nghiệm ba chính sách dùng commit `e624c9b`.

| File | Nội dung |
|---|---|
| `solvers.json` | Cấu hình của CBS gốc, CG và WDG |
| `mode_a.jsonl` | CG và WDG, đợt song song: 450 instance × 3 phiên bản, 6 tiến trình, 4.096 MiB. Dùng cho số instance giải được, số nút CT và peak RAM |
| `mode_b.jsonl` | CG và WDG, đợt tuần tự: scenario random 1-5, 270 cấu hình |
| `timing-pcore.jsonl` | CG và WDG, đo lại runtime trên P-core: 77 instance × 3 phiên bản × 3 lần |
| `policies_mode_a.jsonl` | Ba chính sách, đợt song song: 450 instance × 3 chính sách, 6 tiến trình, 4.096 MiB |
| `policies_mode_b.jsonl` | Ba chính sách, đợt tuần tự: scenario random 1-5, 270 cấu hình |

Mỗi dòng trong file `.jsonl` là một lần chạy. Đường dẫn tuyệt đối và tên máy đã được thay bằng đường dẫn tương đối và `tv1-i7-12700H`, các trường còn lại giữ nguyên.

`policies_mode_a.jsonl` có 1.356 dòng cho 1.350 cấu hình. Sáu lần chạy có trạng thái `error` do không ghi được file kết quả tạm và đã được chạy lại ở cuối file, tất cả đều hết thời gian. Sáu lần chạy lại này ghi commit `e624c9b-dirty` vì thư mục làm việc khi đó có thay đổi chưa commit. Khi một cấu hình xuất hiện nhiều lần, các script lấy dòng cuối cùng.

## Lập lại bảng và hình

Cần Python 3.10 trở lên, `scipy` và `matplotlib`. Chạy từ thư mục gốc của repo:

```bash
# Ba chính sách: hình runtime, số nút CT và bảng profiling
python scripts/plot-agent-scaling.py --mode-a results/cg-wdg/policies_mode_a.jsonl \
  --mode-b results/cg-wdg/policies_mode_b.jsonl --out-dir <thư mục xuất hình>
python scripts/make-profiling-table.py --input results/cg-wdg/policies_mode_b.jsonl --out-dir <thư mục xuất hình>

# CG và WDG
python scripts/analyze-heuristic-benchmark.py results/cg-wdg/mode_a.jsonl results/cg-wdg/policies_mode_a.jsonl
python scripts/summarize-heuristic-runtime.py results/cg-wdg/timing-pcore.jsonl
python scripts/print-heuristic-report-numbers.py results/cg-wdg
python scripts/plot-heuristic-expansions.py results/cg-wdg/mode_a.jsonl <thư mục xuất hình>
```

## Đo lại từ đầu

Các đợt song song và tuần tự dùng `scripts/run-cbs-benchmark.py`. Với CG và WDG, truyền `--solvers results/cg-wdg/solvers.json`. Với ba chính sách, dùng `solvers_ablation.json` của TV3. Các tham số khác như trong README ở thư mục gốc. Manifest là `manifest_test.csv` của TV3, còn `tv4_cli` là chương trình kiểm tra độc lập của TV4.

Đợt đo trên P-core chỉ chạy trên Windows và cố định tiến trình vào các CPU logic 0-11 của i7-12700H. Script cần được chạy từ thư mục chứa `mapf_solver.exe` và `movingai/`:

```bash
python <repo>/scripts/measure-heuristic-runtime.py <repo>/results/cg-wdg/mode_b.jsonl timing-pcore.jsonl 3
```
