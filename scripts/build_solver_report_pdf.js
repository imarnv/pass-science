// Renders docs/solver_study/SOLVER_STUDY.md (with its figures) to a PDF (A4)
// using pandoc + headless Chromium. Development-only helper.
// Usage: node scripts/build_solver_report_pdf.js <out.pdf>
const { chromium } = require("playwright");
const { execFileSync } = require("child_process");
const path = require("path");

const root = path.resolve(__dirname, "..");
const dir = path.join(root, "docs", "solver_study");
const out = path.resolve(process.argv[2] || path.join(dir, "SOLVER_STUDY.pdf"));
const body = execFileSync("pandoc", [path.join(dir, "SOLVER_STUDY.md"), "-f", "gfm+tex_math_dollars", "-t", "html", "--mathml"],
  { encoding: "utf8" });

const css = `
  @page { size: A4; margin: 15mm 16mm 16mm; }
  body { font: 9.8pt/1.45 "Georgia", "Times New Roman", serif; color: #1d1d1f; }
  h1 { font: 600 17pt/1.2 "Helvetica Neue", Arial, sans-serif; margin: 0 0 4pt; }
  h2 { font: 600 12.5pt/1.3 "Helvetica Neue", Arial, sans-serif; margin: 14pt 0 5pt; padding-top: 6pt; border-top: 1px solid #ccc; }
  h2, h3 { page-break-after: avoid; break-after: avoid; }
  h3 { font: 600 10.5pt/1.3 "Helvetica Neue", Arial, sans-serif; margin: 10pt 0 4pt; }
  p { margin: 0 0 6pt; text-align: justify; } ul, ol { margin: 0 0 6pt; padding-left: 16pt; } li { margin: 1.5pt 0; }
  table { border-collapse: collapse; margin: 5pt 0 8pt; font: 8.4pt/1.35 "Helvetica Neue", Arial, sans-serif; width: 100%; page-break-inside: avoid; }
  th, td { border-bottom: 1px solid #e2e2e6; padding: 2.5pt 4pt; text-align: left; vertical-align: top; }
  th { color: #555; font-weight: 600; border-bottom-color: #bbb; }
  img { max-width: 100%; max-height: 78mm; display: block; margin: 6pt auto 2pt; }
  p:has(> img) { page-break-inside: avoid; text-align: center; }
  em { color: #444; }
  .caption, p > em:only-child { font-size: 8.4pt; color: #555; display: block; text-align: center; margin-bottom: 8pt; }
  blockquote { margin: 6pt 0; padding: 4pt 10pt; border-left: 3px solid #2a6f97; background: #f4f7fa; }
  .pb { page-break-before: always; }
  code { font: 8.4pt Consolas, Menlo, monospace; }
`;

(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const html = `<!doctype html><meta charset="utf-8"><style>${css}</style>${body}`;
  const tmp = path.join(dir, ".render.html");
  require("fs").writeFileSync(tmp, html);
  await page.goto("file://" + tmp, { waitUntil: "load" });
  require("fs").unlinkSync(tmp);
  await page.pdf({
    path: out, format: "A4", printBackground: true, displayHeaderFooter: true,
    headerTemplate: "<span></span>",
    footerTemplate: '<div style="font-size:7.5px;width:100%;text-align:center;color:#888">Thermal solver comparison · Arnav Mehta (RA2311056010137) · page <span class="pageNumber"></span> of <span class="totalPages"></span></div>',
  });
  await browser.close();
  console.log("wrote", out);
})();
