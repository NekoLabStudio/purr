"""Check the current guides and rendered class reference after building the site."""
from html.parser import HTMLParser
from pathlib import Path
import re
import sys
from urllib.parse import unquote, urljoin, urlsplit
from xml.etree import ElementTree


class Page(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.ids = set()
        self.links = set()
        self.blocks = []
        self.text = []
        self.article = False
        self.block = False
        self.feed(path.read_text(encoding="utf-8"))
        self.close()

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if "id" in attrs:
            self.ids.add(attrs["id"])
        if tag == "article":
            self.article = True
        if tag == "a" and "href" in attrs:
            self.links.add(attrs["href"])
        if tag == "pre":
            self.block = True
            self.blocks.append("")

    def handle_endtag(self, tag):
        if tag == "article":
            self.article = False
        if tag == "pre":
            self.block = False

    def handle_data(self, text):
        if self.block:
            self.blocks[-1] += text
        elif self.article:
            self.text.append(text)


def check(site):
    repo = Path(__file__).resolve().parents[1]
    pages = {}
    errors = []
    for path in site.rglob("index.html"):
        relative = path.relative_to(site)
        # Released guides are snapshots. Only validate destinations in them when linked from Edge.
        if re.fullmatch(r"\d+\.\d+", relative.parts[0]):
            continue
        pages[path] = Page(path)

    if site / "index.html" not in pages:
        errors.append("Missing site index")
    destinations = {path: page.ids for path, page in pages.items()}
    for path, page in pages.items():
        source = path.relative_to(site)
        for link in sorted(page.links):
            target = urlsplit(urljoin("/purr/" + str(source), link))
            if target.netloc or target.scheme:
                continue
            if not target.path.startswith("/purr/"):
                errors.append(f"{source}: link outside site {link}")
                continue
            file = site / unquote(target.path[len("/purr/"):])
            if file.is_dir():
                file /= "index.html"
            if not file.is_file():
                errors.append(f"{source}: missing page {link}")
            elif target.fragment:
                if file not in destinations:
                    destinations[file] = Page(file).ids
                if unquote(target.fragment) not in destinations[file]:
                    errors.append(f"{source}: missing anchor {link}")

        if source.parts[0] == "reference":
            raw = re.search(r"\[/?(?:code(?:block)?|lb|rb|method|param|member|signal|constant|enum)(?: |\])|\]\(https?://", "".join(page.text))
            if raw:
                errors.append(f"{source}: unconverted markup {raw[0]}")

    # Compare examples with the original XML, including significant GDScript indentation.
    for file in repo.glob("modules/*/doc_classes/*.xml"):
        if file.parts[-3] == "godotsteam":
            continue
        page = pages.get(site / "reference" / file.stem / "index.html")
        if not page:
            errors.append(f"{file.stem}: missing class reference")
            continue
        root = ElementTree.parse(file).getroot()
        for entry in root.findall("methods/method") + root.findall("signals/signal"):
            if not (entry.findtext("description") or "").strip():
                errors.append(f"{file.stem}.{entry.get('name')}: missing description")
        for example in re.findall(r"\[codeblock[^\]]*\](.*?)\[/codeblock\]", "".join(root.itertext()), re.S):
            lines = example.strip("\n\r").splitlines()
            prefix = re.match(r"\s*", lines[0])[0]
            expected = "\n".join(line.removeprefix(prefix).rstrip() for line in lines).strip()
            if expected not in page.blocks:
                errors.append(f"{file.stem}: misformatted example starting with {expected.splitlines()[0]}")
    if errors:
        raise SystemExit("\n".join(errors))
    print(f"Checked {len(pages)} current pages, local links and class examples.")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
