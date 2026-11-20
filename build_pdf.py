"""Build <NAME>.pdf from <NAME>.md with figures inlined.
   python build_pdf.py [NAME]     (default PLAN_REPORT; e.g. FINAL_REPORT)"""
import base64, pathlib, re, subprocess, sys
import markdown

here = pathlib.Path(__file__).resolve().parent
name = sys.argv[1] if len(sys.argv) > 1 else "PLAN_REPORT"
md = (here / f"{name}.md").read_text(encoding="utf-8")

# inline SVG figures so the PDF has no external dependencies
def inline(m):
    return (here / m.group(1)).read_text(encoding="utf-8")
# Python-Markdown quirks: lists need a blank line before them and 4-space nesting
lines, fixed = md.splitlines(), []
is_item = lambda s: re.match(r"\s*([-*]|\d+\.)\s", s) is not None
for ln in lines:
    if is_item(ln) and fixed and fixed[-1].strip() and not is_item(fixed[-1]):
        fixed.append("")
    # numbered -> bullet switch at top level starts a new list
    if (re.match(r"[-*]\s", ln) and fixed and re.match(r"\d+\.\s", fixed[-1])):
        fixed += ["", "<!-- -->", ""]
    m = re.match(r"^( +)(?=([-*]|\d+\.)\s)", ln)
    if m:
        ln = " " * (len(m.group(1)) * 2) + ln.lstrip(" ")
    fixed.append(ln)
md = "\n".join(fixed)
html_body = markdown.markdown(md, extensions=["tables", "fenced_code"])
html_body = re.sub(r'<img src="([^"]+\.svg)"[^>]*>', inline, html_body)
def inline_png(m):
    data = base64.b64encode((here / m.group(1)).read_bytes()).decode()
    return f'<img src="data:image/png;base64,{data}" alt="{m.group(2)}">'
html_body = re.sub(r'<img alt="([^"]*)" src="([^"]+\.png)" */?>', lambda m: inline_png(type("M", (), {"group": lambda self, i: (m.group(2) if i == 1 else m.group(1))})()), html_body)

css = """
@page { size: Letter; margin: 0.7in 0.75in; }
body { font-family: 'Segoe UI', Helvetica, Arial, sans-serif; font-size: 10.5pt; line-height: 1.38; color: #111; }
h1 { font-size: 17pt; margin: 0 0 8px; }
h2 { font-size: 13pt; margin: 16px 0 6px; border-bottom: 1px solid #ccc; padding-bottom: 2px; }
ul { margin: 4px 0 6px; padding-left: 20px; } li { margin: 2px 0; }
table { border-collapse: collapse; width: 100%; margin: 6px 0; font-size: 9.5pt; page-break-inside: auto; }
th, td { border: 1px solid #999; padding: 3px 6px; vertical-align: top; text-align: left; }
th { background: #eee; } tr { page-break-inside: avoid; }
code { font-family: Consolas, monospace; font-size: 9.2pt; background: #f3f3f3; padding: 0 2px; }
figure { margin: 10px 0; page-break-inside: avoid; text-align: center; }
figure svg { width: 100%; height: auto; }
figcaption { font-size: 9.5pt; color: #333; margin-top: 4px; text-align: left; }
p { margin: 5px 0; }
img { display: block; max-width: 82%; height: auto; margin: 6px auto; page-break-inside: avoid; }
pre { background: #f3f3f3; padding: 6px 8px; font-size: 9pt; page-break-inside: avoid; }
blockquote { margin: 6px 0; padding: 4px 10px; border-left: 3px solid #c80; background: #fff8e6; }
"""
html = f"<!doctype html><html><head><meta charset='utf-8'><title>{name}</title><style>{css}</style></head><body>{html_body}</body></html>"
out_html = here / f"{name}.html"
out_html.write_text(html, encoding="utf-8")

chrome = r"C:\Program Files\Google\Chrome\Application\chrome.exe"
out_pdf = here / f"{name}.pdf"
subprocess.run([chrome, "--headless=new", "--disable-gpu", "--no-pdf-header-footer",
                f"--print-to-pdf={out_pdf}", out_html.as_uri()], check=True, timeout=120)
print("wrote", out_pdf, out_pdf.stat().st_size, "bytes")
