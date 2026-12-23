# Báo cáo phần TV1

Phần TV1 trong báo cáo chung của nhóm (Chủ đề 9, MAPF): Space-Time A*, CBS, phân tích độ phức tạp, thí nghiệm theo số tác tử và phần mở rộng CG, WDG. Bản đọc nhanh là [`BAO_CAO_TV1.pdf`](BAO_CAO_TV1.pdf).

| Đường dẫn | Nội dung |
|---|---|
| `BAO_CAO_TV1.tex` | File chính để biên dịch riêng phần TV1 |
| `chapters/` | Nội dung từng chương, giống các file `*_TV1.tex` trong báo cáo chung |
| `tv1_*.pdf` | Các hình dùng trong báo cáo |
| `nguon-hinh/` | Mã TikZ của ba hình minh họa |

Biên dịch bằng cách chạy lệnh sau hai lần trong thư mục này:

```bash
pdflatex BAO_CAO_TV1.tex
```

Số mục, số hình và số bảng trong bản này khác báo cáo chung vì chỉ gồm phần TV1.

## Phiên bản mã nguồn và dữ liệu

- Thí nghiệm so sánh First, Earliest và Cardinal-first dùng commit `e624c9b`.
- Thí nghiệm CG và WDG dùng commit `0637fcf`.
- Dữ liệu của cả hai thí nghiệm và cách lập lại bảng, hình nằm ở [`results/cg-wdg/`](../../results/cg-wdg/README.md).
