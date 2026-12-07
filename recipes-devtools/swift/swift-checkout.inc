SWIFT_USE_CHECKOUT_CONFIG ?= "0"
SWIFT_CHECKOUT_TAG ?= "${SWIFT_TAG}"
SWIFT_USE_SSH ?= "0"
SWIFT_USE_GITHUB_TOKEN ?= "0"

SWIFT_DEPENDENCY_REPOS_DIR = "${DL_DIR}/swift-project"
SWIFT_CHECKOUT_CONFIG = "${THISDIR}/files/checkout-config.json"

def swift_checkout_note(d, message):
    import bb.msg
    if bb.msg.loggerDefaultLogLevel <= bb.msg.BBLogFormatter.VERBOSE:
        bb.note(f"{d.getVar('PN')}: {message}")

def swift_uses_checkout_config(d):
    return d.getVar("SWIFT_USE_CHECKOUT_CONFIG") == "1"

def swift_mirror_path(url, d):
    import bb.data, bb.fetch2
    if "://" in url:
        rest = url.split("://", 1)[1].split("@", 1)[-1]
    else:
        rest = url.split("@", 1)[-1].replace(":", "/", 1)
    data = bb.data.createCopy(d)
    data.setVar("SRCREV_swift-mirror", "0" * 40)
    giturl = f"git://{rest};protocol=https;nobranch=1;name=swift-mirror"
    return bb.fetch2.FetchData(giturl, data).localpath

def swift_url(d):
    from bb.fetch2 import URI
    for each_entry in (d.getVar("SRC_URI") or "").split():
        uri = URI(each_entry)
        if uri.scheme == "git" and uri.params.get("name") == "swift":
            return f"https://{uri.hostname}{uri.path}"
    bb.fatal("no git entry named swift in SRC_URI")

SWIFT_MIRROR = "${@swift_mirror_path(swift_url(d), d)}"

def swift_https_url(url):
    if "://" in url:
        scheme, rest = url.split("://", 1)
        return f"{scheme}://{rest.split('@', 1)[-1]}"
    return "https://" + url.split("@", 1)[-1].replace(":", "/", 1)

def swift_checkout_command(d, clone_flag="--clone"):
    command = ["./utils/update-checkout", clone_flag]
    if swift_uses_checkout_config(d):
        command += ["--scheme", "repro", "--config", d.getVar("SWIFT_CHECKOUT_CONFIG")]
    else:
        command += ["--tag", d.getVar("SWIFT_CHECKOUT_TAG")]
    return command

def swift_checkout_pin(d):
    if swift_uses_checkout_config(d):
        import json
        with open(d.getVar("SWIFT_CHECKOUT_CONFIG")) as f:
            return json.load(f)["branch-schemes"]["repro"]["repos"]["swift"]
    return d.getVar("SWIFT_CHECKOUT_TAG")

def swift_git_env(d):
    import base64, os
    env = dict(os.environ)
    clone_flag = "--clone"
    if d.getVar("SWIFT_USE_SSH") == "1":
        clone_flag = "--clone-with-ssh"
        if os.environ.get("SSH_KEY_FILE_PATH"):
            env["GIT_SSH_COMMAND"] = "ssh -i %s -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new" % os.environ["SSH_KEY_FILE_PATH"]
    elif d.getVar("SWIFT_USE_GITHUB_TOKEN") == "1":
        env["GIT_CONFIG_GLOBAL"] = "/dev/null"
        env["GIT_CONFIG_COUNT"] = "1"
        env["GIT_CONFIG_KEY_0"] = "http.https://github.com/.extraheader"
        env["GIT_CONFIG_VALUE_0"] = f"AUTHORIZATION: basic {base64.b64encode(('x-access-token:' + os.environ.get('GITHUB_TOKEN', '')).encode()).decode()}"
    return env, clone_flag

def swift_remote_url(url, d):
    if d.getVar("SWIFT_USE_SSH") == "1" and url.startswith("https://github.com/"):
        return "git@github.com:" + url[len("https://github.com/"):]
    return url
def swift_repo_origin(repo):
    import subprocess
    return subprocess.check_output(["git", "-C", repo, "remote", "get-url", "origin"]).decode().strip()

def swift_dependency_repos(directory):
    for each_key in sorted(os.listdir(directory)):
        repo = os.path.join(directory, each_key)
        if each_key != "swift" and os.path.isdir(os.path.join(repo, ".git")):
            yield repo

def swift_dependency_repos_cleanup(directory, env):
    import bb
    bb.process.run(f"find {directory} -path '*/.git/*' -name '*.lock' -delete", shell=True, env=env)
    for each_repo in swift_dependency_repos(directory):
        bb.process.run(["git", "-C", each_repo, "reset", "--hard", "HEAD"], env=env)
        bb.process.run(["git", "-C", each_repo, "clean", "-fdx"], env=env)

def swift_checkout_lock(d):
    import os
    import bb.utils
    return bb.utils.lockfile(os.path.join(d.getVar("DL_DIR"), "swift-checkout.lock"))

do_fetch[postfuncs] += "swift_fetch_checkout"
python swift_fetch_checkout() {
    import os, subprocess
    import bb

    lf = swift_checkout_lock(d)
    try:
        swift_checkout_note(d, "swift_fetch_checkout: start")
        project = d.getVar("SWIFT_DEPENDENCY_REPOS_DIR")
        bb.utils.mkdirhier(project)

        env, clone_flag = swift_git_env(d)

        swift = os.path.join(project, "swift")
        if not os.path.isdir(os.path.join(swift, ".git")):
            swift_checkout_note(d, f"swift_fetch_checkout: cloning swift into {swift}")
            bb.process.run(["git", "clone", "-s", "-n", d.getVar("SWIFT_MIRROR"), swift], env=env)
        pin = swift_checkout_pin(d)
        sha = subprocess.check_output(["git", "--git-dir", d.getVar("SWIFT_MIRROR"), "rev-parse", pin + "^{commit}"], env=env).decode().strip()
        swift_checkout_note(d, f"swift_fetch_checkout: checking out swift at {pin} ({sha})")
        bb.process.run(["git", "-C", swift, "checkout", "--detach", sha], env=env)

        # cleanup in case command was aborted
        swift_dependency_repos_cleanup(project, env)

        command = swift_checkout_command(d, clone_flag)
        swift_checkout_note(d, f"swift_fetch_checkout: running {' '.join(command)}, at: {swift}")
        result = subprocess.run(command, cwd=swift, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.stdout:
            for each_line in result.stdout.decode().splitlines():
                if result.returncode:
                    bb.error(f"{d.getVar('PN')}: {each_line}")
                else:
                    swift_checkout_note(d, each_line)
        result.check_returncode()

        dependencies = list(swift_dependency_repos(project))

        for each_dependency in dependencies:
            mirror = swift_mirror_path(swift_repo_origin(each_dependency), d)
            swift_checkout_note(d, f"swift_fetch_checkout: mirroring from {each_dependency} to {mirror}")
            bb.process.run(["git", "-C", each_dependency, "branch", "-f", "oe-checkout", "HEAD"], env=env)
            if not os.path.isdir(mirror):
                bb.process.run(["git", "clone", "--mirror", each_dependency, mirror], env=env)
            bb.process.run(["git", "--git-dir", mirror, "fetch", each_dependency,
                            "+refs/heads/*:refs/heads/*",
                            "+refs/tags/*:refs/tags/*",
                            "+refs/remotes/origin/*:refs/remotes/origin/*"], env=env)
            refs = subprocess.check_output(["git", "--git-dir", mirror, "for-each-ref",
                                            "--format=%(refname)", "refs/remotes/origin/"], env=env).decode().split()
            for each_ref in refs:
                branch = each_ref.split("/", 3)[-1]
                if branch != "HEAD":
                    bb.process.run(["git", "--git-dir", mirror, "update-ref", f"refs/heads/{branch}", each_ref], env=env)
        swift_checkout_note(d, "swift_fetch_checkout: done")
    finally:
        bb.utils.unlockfile(lf)
}

do_unpack[postfuncs] += "swift_unpack_checkout"
python swift_unpack_checkout() {
    import os, subprocess

    lf = swift_checkout_lock(d)
    try:
        swift_checkout_note(d, "swift_unpack_checkout: start")
        subprocess.run(["git", "-C", d.getVar("S"), "remote", "set-url", "origin", f"file://{d.getVar('SWIFT_MIRROR')}"], check=True)

        urls = [swift_https_url(swift_repo_origin(repo))
                for repo in swift_dependency_repos(d.getVar("SWIFT_DEPENDENCY_REPOS_DIR"))]

        env = dict(os.environ)
        env["GIT_CONFIG_GLOBAL"] = "/dev/null"
        count = 0
        for each_url in urls:
            env[f"GIT_CONFIG_KEY_{count}"] = f"url.{swift_mirror_path(each_url, d)}.insteadOf"
            env[f"GIT_CONFIG_VALUE_{count}"] = each_url
            count += 1
        env["GIT_CONFIG_COUNT"] = str(count)

        command = swift_checkout_command(d)
        swift_checkout_note(d, f"swift_unpack_checkout: running {' '.join(command)}, at: {d.getVar('S')}")
        result = subprocess.run(command, cwd=d.getVar("S"), env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.stdout:
            for each_line in result.stdout.decode().splitlines():
                if result.returncode:
                    bb.error(f"{d.getVar('PN')}: {each_line}")
                else:
                    swift_checkout_note(d, each_line)
        result.check_returncode()

        for each_repo, each_url in zip(swift_dependency_repos(d.getVar("UNPACKDIR")), urls):
            subprocess.run(["git", "-C", each_repo, "remote", "set-url", "origin", swift_remote_url(each_url, d)], check=True)
        subprocess.run(["git", "-C", d.getVar("S"), "remote", "set-url", "origin", swift_remote_url(swift_url(d), d)], check=True)
        swift_checkout_note(d, "swift_unpack_checkout: done")
    finally:
        bb.utils.unlockfile(lf)
}
