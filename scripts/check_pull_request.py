"""Publish the required contribution statuses using only trusted base-branch code."""

import json
import os
import re
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


MIT = "MIT contribution agreement (verified)"
ISSUE = "Linked issue (verified)"
AGREEMENT = ("I have read and agree to the [contribution licensing terms]"
             "(https://github.com/bve/OpenOSC/blob/main/CONTRIBUTING.md#contribution-licensing) "
             "and license the original material in my contribution under the MIT License.")
# PR numbers are assigned once, even when a PR is updated or reopened.
LAST_PR_BEFORE_ISSUE_RULE = 585
REFERENCE = re.compile(
    r"(?<!\S)(?:fix(?:es|ed)?|close[sd]?|resolve[sd]?|refs?):?[ \t]+"
    r"(?:#|bve/OpenOSC#|https://github\.com/bve/OpenOSC/issues/)"
    r"([1-9][0-9]{0,9})(?=$|[\s,;:!?)\]]|\.(?:\s|$))", re.IGNORECASE | re.ASCII
)


def description_lines(body):
    """Keep the contribution checklist and prose outside comments and code fences."""
    body = re.sub(r"<!--.*?(?:-->|\Z)", lambda m: re.sub(r"[^\r\n]", " ", m[0]), body, flags=re.DOTALL)
    fence = ""
    for line in body.splitlines():
        marker = re.match(r"^ {0,3}(`{3,}|~{3,})(.*)$", line)
        if fence:
            if marker and marker[1].startswith(fence) and not marker[2].strip():
                fence = ""
        elif marker:
            fence = marker[1]
        else:
            yield line.rstrip()


def issue_numbers(lines):
    seen = set()
    for line in lines:
        if line.startswith(("    ", "\t")) or line.lstrip().startswith(">"):
            continue
        for match in REFERENCE.finditer(re.sub(r"`+[^`]*`+", " ", line)):
            number = int(match[1])
            if number not in seen:
                seen.add(number)
                yield number


def agreement(lines):
    if any(line in ("- [x] " + AGREEMENT, "- [X] " + AGREEMENT) for line in lines):
        return "success", "MIT contribution agreement confirmed"
    return "failure", "Check the MIT contribution agreement in the PR description"


class Repository:
    def __init__(self):
        repo = os.environ["GITHUB_REPOSITORY"]
        self.url = f'{os.environ["GITHUB_API_URL"]}/repos/{repo}'
        self.run = f'{os.environ["GITHUB_SERVER_URL"]}/{repo}/actions/runs/{os.environ["GITHUB_RUN_ID"]}'

    def api(self, path, data=None):
        headers = {
            "Accept": "application/vnd.github+json",
            "Authorization": "Bearer " + os.environ["GITHUB_TOKEN"],
            "Content-Type": "application/json",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        request = Request(f"{self.url}/{path}", None if data is None else json.dumps(data).encode(), headers)
        with urlopen(request, timeout=15) as response:
            return json.load(response)

    def is_issue(self, number):
        try:
            issue = self.api(f"issues/{number}")
        except HTTPError as error:
            error.close()
            if error.code in (404, 410):
                return False
            raise
        # GitHub also returns PRs here and can redirect transferred issues.
        return ("pull_request" not in issue and issue["number"] == number
                and issue["repository_url"].lower() == self.url.lower())

    def status(self, sha, context, state, description):
        self.api(f"statuses/{sha}", {
            "context": context, "state": state, "description": description, "target_url": self.run,
        })


def linked_issue(repo, number, lines):
    if number <= LAST_PR_BEFORE_ISSUE_RULE:
        return "success", "This pull request predates the linked issue requirement"
    for candidate in issue_numbers(lines):
        if repo.is_issue(candidate):
            return "success", f"References bve/OpenOSC issue #{candidate}"
    return "failure", "Add Fixes #123 or Refs #123 with an existing bve/OpenOSC issue number to the PR description"


def check(repo, number, issue_only=False):
    if not isinstance(number, int) or number < 1:
        raise ValueError("Invalid pull request number")

    for _ in range(3):
        pull = repo.api(f"pulls/{number}")
        if pull["state"] != "open" or pull["base"]["ref"] != "main":
            raise SystemExit("These checks apply to open pull requests targeting main.")
        sha = pull["head"]["sha"]
        lines = list(description_lines(pull["body"] or ""))
        results = {}
        if not issue_only:
            repo.status(sha, MIT, "pending", "Checking the contribution agreement")
            results[MIT] = agreement(lines)
        repo.status(sha, ISSUE, "pending", "Checking the issue reference in the PR description")
        try:
            results[ISSUE] = linked_issue(repo, number, lines)
        except (URLError, TimeoutError):
            results[ISSUE] = "error", "GitHub could not verify the issue. Re-run the contribution checks."

        latest = repo.api(f"pulls/{number}")
        if (latest["state"], latest["base"]["ref"], latest["head"]["sha"], latest["body"]) != (
                "open", "main", sha, pull["body"]):
            continue
        for context, (state, description) in results.items():
            repo.status(sha, context, state, description)
            print(context, state, description)
        if any(state != "success" for state, _ in results.values()):
            raise SystemExit(1)
        return
    raise SystemExit("The pull request changed repeatedly during the check. Re-run the workflow.")


if __name__ == "__main__":
    with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as event:
        payload = json.load(event)
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch":
        inputs = payload["inputs"]
        check(Repository(), int(inputs["pull_request"]), inputs.get("issue_only") == "true")
    else:
        check(Repository(), payload["pull_request"]["number"])
