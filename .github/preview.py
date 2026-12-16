"""Select an AXIS preview number without mutating tags or releases."""
import os
import re
import subprocess


def choose(rows, sha):
    versions = {}
    for row in rows:
        target, name = row.split()
        if re.fullmatch(r"v[0-9]+(?:\.[0-9]+){0,2}", name):
            versions[name] = target
    same = [tag for tag, target in versions.items() if target == sha]
    if same:
        return max(same, key=lambda tag: tuple(map(int, tag[1:].split("."))))
    return "v" + str(1 + max((int(t[1:].split(".")[0]) for t in versions), default=0))


def api(path, query):
    return subprocess.check_output(
        ["gh", "api", "--paginate", "repos/" + os.environ["GITHUB_REPOSITORY"] + path,
         "--jq", query], text=True).splitlines()


if __name__ == "__main__":
    tag = ""
    if os.environ["GITHUB_EVENT_NAME"] == "push":
        if os.environ["GITHUB_REF_TYPE"] == "tag":
            tag = os.environ["GITHUB_REF_NAME"]
            if not re.fullmatch(r"v[0-9]+(?:\.[0-9]+){0,2}", tag):
                raise SystemExit("Expected a numeric version tag")
        else:
            tags = api("/tags?per_page=100", '.[] | .commit.sha + " " + .name')
            tag = choose(tags, os.environ["GITHUB_SHA"])
        existing = api("/releases?per_page=100", ".[] | .tag_name")
        if tag in existing:
            print("Already released", tag)
            raise SystemExit(0)
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print("build=yes", file=output)
        print("tag=" + tag, file=output)
    print("Building", tag or "manual check")
