"""Printable Blipscope DIY Kit build guide (US Letter PDF) from the support page.

The single source is the "Building a DIY Kit" section of proxy/pages/support.html.
This copies that section into a light, print-styled page, points its pictures at
the local docs/images/build-guide-v5/ files (the page itself loads them from
GitHub, which only works once they are on main), and prints it with headless
Chrome or Edge to docs/Blipscope-Build-Guide.pdf.

  py -3.13 tools/build-guide/make_pdf.py          (from the repo root)

Re-run it whenever the kit section or its pictures change.

CI's binary-strings check (scripts/check_binary_strings.py) does not read PDFs: it
allows one only by its exact SHA-256 in scripts/binary-allow.txt, after a recorded
text read. A rebuilt PDF has a new hash, so after writing it this runs that text read
(scripts/check_wifi.py's patterns over every line, plus user-directory paths) and
prints the allowlist line to replace. Paste it in only if the counts are all zero.
"""
import hashlib, os, re, shutil, subprocess, sys, tempfile, pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
PAGE = ROOT / 'proxy' / 'pages' / 'support.html'
IMAGES = ROOT / 'docs' / 'images' / 'build-guide-v5'
OUT = ROOT / 'docs' / 'Blipscope-Build-Guide.pdf'
RAW = 'https://raw.githubusercontent.com/Valar-Systems/valar-scopes/main/docs/images/build-guide-v5/'
BROWSERS = [r'C:\Program Files\Google\Chrome\Application\chrome.exe',
            r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe',
            r'C:\Program Files\Microsoft\Edge\Application\msedge.exe']

CSS = """
  @page { size: Letter; margin: 0.6in 0.65in 0.7in; }
  body { font-family: 'Segoe UI', Inter, system-ui, sans-serif; color: #1d2126; font-size: 10.5pt; line-height: 1.45; margin: 0; }
  .masthead { border-bottom: 2px solid #1d2126; padding-bottom: 6px; margin-bottom: 12px; }
  .masthead h1 { font-size: 20pt; margin: 0; letter-spacing: .01em; }
  .masthead .by { display: block; font-size: 9pt; color: #5b636d; margin-top: 2px; }
  h2 { display: none; }  /* the masthead already names the guide */
  h3 { font-size: 12.5pt; margin: 16px 0 4px; break-after: avoid; }
  p { margin: 0 0 8px; }
  ul, ol { margin: 0 0 10px 20px; padding: 0; }
  li { margin-bottom: 6px; }
  ol > li { break-inside: avoid; margin-bottom: 12px; }
  a { color: #1d6b45; text-decoration: none; }
  b { font-weight: 600; }
  figure.step { margin: 6px 0 0; border: 1px solid #d5d9de; border-radius: 6px; overflow: hidden; break-inside: avoid; }
  figure.step img { display: block; width: 100%; height: auto; max-height: 2.75in; object-fit: contain; background: #fff; }
  figure.step figcaption { font-size: 8.5pt; color: #5b636d; background: #f3f5f7; padding: 4px 10px; border-top: 1px solid #d5d9de; }
  .note { border: 1px solid #d5d9de; border-left: 3px solid #e0a33a; border-radius: 0 6px 6px 0; padding: 8px 12px; margin: 10px 0; background: #fbf8f1; break-inside: avoid; }
  .note p { margin: 0; }
  .foot { margin-top: 14px; font-size: 9pt; color: #5b636d; }
"""


def main():
    html = PAGE.read_text(encoding='utf-8')
    m = re.search(r'<section class="blk">\s*<h2 id="kit">.*?</section>', html, re.S)
    if not m:
        sys.exit('kit section not found in ' + str(PAGE))
    sec = m.group(0)
    # the page's pointer to this PDF has no place inside the PDF
    sec = re.sub(r'\s*<p>Would rather build from paper\?.*?</p>', '', sec, flags=re.S)
    sec = sec.replace('href="#setup"', 'href="https://scopes.valarsystems.com/blipscope/support#setup"')
    sec = sec.replace('carry on with setup below', 'carry on with setup on the support page')
    missing = [n for n in re.findall(re.escape(RAW) + r'([\w.-]+)', sec) if not (IMAGES / n).exists()]
    if missing:
        sys.exit('missing images: %s' % missing)
    sec = sec.replace(RAW, IMAGES.as_uri() + '/').replace(' loading="lazy"', '')
    doc = ('<!doctype html><html lang="en"><head><meta charset="utf-8"><title>Blipscope DIY Kit Build Guide</title>'
           '<style>%s</style></head><body><div class="masthead"><h1>Blipscope DIY Kit: Build Guide</h1>'
           '<span class="by">Valar Systems · scopes.valarsystems.com/blipscope/support</span></div>%s'
           '<p class="foot">Setup and troubleshooting: scopes.valarsystems.com/blipscope/support</p></body></html>') % (CSS, sec)
    browser = next((b for b in BROWSERS if os.path.exists(b)), None)
    if not browser:
        sys.exit('no Chrome or Edge found')
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / 'guide.html'
        src.write_text(doc, encoding='utf-8')
        # print to a temp file first: Chrome exits 0 even when it can't write the
        # target (e.g. the PDF is open in a viewer), which would leave a stale PDF
        pdf = pathlib.Path(tmp) / 'guide.pdf'
        subprocess.run([browser, '--headless=new', '--disable-gpu', '--no-pdf-header-footer', '--allow-file-access-from-files',
                        '--print-to-pdf=' + str(pdf), src.as_uri()], check=True, capture_output=True, timeout=120)
        if not pdf.exists() or pdf.stat().st_size == 0:
            sys.exit('the browser wrote no PDF')
        try:
            shutil.copyfile(pdf, OUT)
        except PermissionError:
            sys.exit('cannot overwrite %s: close it in your PDF viewer and run again' % OUT)
    print('wrote', OUT, '(%d KB)' % (OUT.stat().st_size // 1024))
    text_read()


def text_read():
    """The text read the binary-strings allowlist records for a PDF, and its new line."""
    try:
        import pymupdf
    except ImportError:
        print('pymupdf not installed: do the text read by hand before re-pinning scripts/binary-allow.txt')
        return
    sys.path.insert(0, str(ROOT / 'scripts'))
    import check_wifi
    doc = pymupdf.open(OUT)
    lines = [ln for page in doc for ln in page.get_text().splitlines()]
    found = [check_wifi.line_findings(ln) for ln in lines]
    findings, contexts = sum(len(c) for c, _ in found), sum(n for _, n in found)
    sep = '[/' + chr(92) + chr(92) + ']'
    userdirs = sum(1 for ln in lines if re.search('(?i)([a-z]:' + sep + 'users' + sep + '[a-z]|/users/[a-z]|/home/(?!runner/)[a-z])', ln))
    links = sorted({l['uri'] for page in doc for l in page.get_links() if l.get('uri')})
    local = [u for u in links if not u.startswith(('https://', 'mailto:'))]
    sha = hashlib.sha256(OUT.read_bytes()).hexdigest()
    print('text read: PyMuPDF %s, %d pages, %d lines, %d findings, %d network contexts, %d user-directory paths, %d non-public links'
          % (pymupdf.VersionBind, doc.page_count, len(lines), findings, contexts, userdirs, len(local)))
    if findings or contexts or userdirs or local:
        print('NOT CLEAN: review the PDF before allowing it')
        return
    print('replace the docs/Blipscope-Build-Guide.pdf line in scripts/binary-allow.txt with:')
    print('pdf\tdocs/Blipscope-Build-Guide.pdf\t%s\tthe DIY Kit build guide (printed from proxy/pages/support.html by '
          'tools/build-guide/make_pdf.py), text read: PyMuPDF %s %d pages, %d lines, 0 findings, 0 network contexts; '
          'no user-directory path; links are public URLs only' % (sha, pymupdf.VersionBind, doc.page_count, len(lines)))


if __name__ == '__main__':
    main()
