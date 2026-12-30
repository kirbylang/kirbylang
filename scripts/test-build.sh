#!/usr/bin/env bash

# Tests of 'krb build' itself that a snapshot can't check (yet).

set -uo pipefail

BIN="${BIN:-./build/debug/krb}"
RUNTIME_BIN="${RUNTIME_BIN:-./build/debug/krb-runtime}"

BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
RUNTIME_BIN="$(cd "$(dirname "$RUNTIME_BIN")" && pwd)/$(basename "$RUNTIME_BIN")"

WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT

PASS=0
FAIL=0

check() {
    local name="$1"
    local expected="$2"
    local actual="$3"

    if [[ "$expected" == "$actual" ]]; then
        PASS=$((PASS + 1))
        echo "  ✅ $name"
    else
        FAIL=$((FAIL + 1))
        echo "  ❌ $name"
        echo "     expected: $expected"
        echo "     actual:   $actual"
    fi
}

check_contains() {
    local name="$1"
    local needle="$2"
    local haystack="$3"

    if [[ "$haystack" == *"$needle"* ]]; then
        PASS=$((PASS + 1))
        echo "  ✅ $name"
    else
        FAIL=$((FAIL + 1))
        echo "  ❌ $name"
        echo "     expected to contain: $needle"
        echo "     actual:              $haystack"
    fi
}

# Runs a command and sets $out (stdout), $err (stderr) and $code (exit code).
capture() {
    local out_file="$WORK_DIR/stdout"
    local err_file="$WORK_DIR/stderr"

    "$@" >"$out_file" 2>"$err_file" </dev/null
    code=$?
    out=$(<"$out_file")
    err=$(<"$err_file")
}

cd "$WORK_DIR"

cat >hello.krb <<'EOF'
fun greet(name: string): string {
  return $"Hello, {name}!";
}

fun main(): unit {
    @println(greet("packaged world"));
}
EOF

cat >args.krb <<'EOF'
fun main(): unit {
    @println(@argc());
    @println(@argv(1) ?? "none");
    @println(@argv(2) ?? "none");
}
EOF

cat >boom.krb <<'EOF'
fun main(): unit {
    @println("before");
    @println([1, 2, 3][@argc() + 10]);
    @println("after");
}
EOF

printf 'fun main(): unit{ let x: number = "not a number"; }\n' >broken.krb

printf 'fun helper(): unit {}\n' >no-main.krb

echo "A built program"

capture "$BIN" build hello.krb -o hello
check_contains "says what it built" "Built hello" "$err"

mkdir elsewhere
cp hello elsewhere/moved
capture bash -c 'cd elsewhere && PATH=/usr/bin:/bin ./moved'
check "runs after being moved, without krb" "Hello, packaged world!" "$out"

printf 'fun main(): unit { @println(@argv(0) ?? "none"); }\n' >zero.krb
capture "$BIN" build zero.krb -o ./zero-app
capture ./zero-app
check "@argv(0) is the program, as it was typed" "./zero-app" "$out"

capture "$BIN" build boom.krb -o boom
capture ./boom
check "stops with the runtime error exit code" "70" "$code"
check "prints what ran before the error" "before" "$out"
check_contains "reports the error with its position" "[boom.krb:3:14] in main()" "$err"

echo
echo "Building over a program that exists"

capture "$BIN" build args.krb -o hello
capture ./hello a
check "replaces it" $'2\na\nnone' "$out"

echo
echo "Choosing the runtime"

mkdir runtimes
cp "$RUNTIME_BIN" runtimes/other-runtime
capture "$BIN" build hello.krb -o with-flag --runtime runtimes/other-runtime
capture ./with-flag
check "uses the runtime given with --runtime" "Hello, packaged world!" "$out"

cp "$RUNTIME_BIN" same-file
capture "$BIN" build hello.krb -o same-file --runtime same-file
check "refuses to overwrite its own runtime" "71" "$code"

echo
echo "A build that fails"

capture "$BIN" build broken.krb -o broken
check "leaves no output" "no" "$([[ -e broken ]] && echo yes || echo no)"

capture "$BIN" build no-main.krb -o no-main
check "refuses a file with no main" "65" "$code"
check_contains "says main is missing" "No 'main' function" "$err"
check "leaves no output" "no" "$([[ -e no-main ]] && echo yes || echo no)"

capture "$BIN" build nope.krb -o nope
check "leaves no output" "no" "$([[ -e nope ]] && echo yes || echo no)"

echo
echo "Building a project with modules"
mkdir -p orders/src orders/bin
printf 'name = "orders"\n' >orders/kirby.project.toml
printf 'pub fun total(): i64 = 12;\n' >orders/src/cart.krb
printf 'use orders::cart;\nfun main(): unit { @println(cart::total()); }\n' >orders/bin/main.krb
"$BIN" build orders/bin/main.krb -o orders-app 2>/dev/null
rm -r orders
out="$(./orders-app 2>/dev/null)"
check "runs without the sources" "12" "$out"

echo "Building a project with a library"

mkdir -p shop/bin shop/src shop/tools
touch shop/kirby.project.toml
printf 'fun shop_name(): string {\n    return "Corner Books";\n}\n' >shop/src/lib.krb
printf 'fun main(): unit {\n    @println(shop_name());\n}\n' >shop/bin/main.krb
printf 'fun shop_name(): string {\n    return "own name";\n}\n\nfun main(): unit {\n    @println(shop_name());\n}\n' >shop/tools/standalone.krb

capture bash -c 'cd shop && "$1" build bin/main.krb -o ../shop-app' _ "$BIN"
capture ./shop-app
check "carries the library with it" "Corner Books" "$out"

capture bash -c 'cd shop && "$1" build tools/standalone.krb -o ../standalone-app' _ "$BIN"
capture ./standalone-app
check "leaves the library out for other files" "own name" "$out"

mkdir -p library/bin library/shelves
printf 'libs = ["shelves/author.krb", "shelves/title.krb"]\n' >library/kirby.project.toml
printf 'fun author(): string {\n    return "Austen";\n}\n' >library/shelves/author.krb
printf 'fun title(): string {\n    return $"Emma by {author()}";\n}\n' >library/shelves/title.krb
printf 'fun main(): unit {\n    @println(title());\n}\n' >library/bin/main.krb

capture bash -c 'cd library && "$1" build bin/main.krb -o ../library-app' _ "$BIN"
capture ./library-app
check "carries every file in libs" "Emma by Austen" "$out"

printf 'libs = [["books::classic", "shelves/author.krb"]]\n' >library/kirby.project.toml
printf 'fun main(): unit {\n    @println(books::classic::author());\n}\n' >library/bin/main.krb

capture bash -c 'cd library && "$1" build bin/main.krb -o ../prefix-app' _ "$BIN"
capture ./prefix-app
check "carries a prefixed library" "Austen" "$out"

echo
echo "The runtime on its own"

capture "$RUNTIME_BIN"
check "has no program to run" "64" "$code"
check_contains "says how to make one" "krb build" "$err"

echo
echo "A damaged program"

capture "$BIN" build hello.krb -o damaged-base
size=$(wc -c <damaged-base)
runtime_size=$(wc -c <"$RUNTIME_BIN")

cp damaged-base wrong-length
printf '\177' | dd of=wrong-length bs=1 seek=$((size - 1)) conv=notrunc 2>/dev/null
capture ./wrong-length
check "a payload length past the file" "71" "$code"
check_contains "is called damaged" "damaged" "$err"

# The first unit starts 4 bytes after the runtime: its length, then "KRBC", a
# 2 byte format version, and the Kirby version's length and text.
cp damaged-base wrong-version
printf 'X' | dd of=wrong-version bs=1 seek=$((runtime_size + 4 + 7)) conv=notrunc 2>/dev/null
capture ./wrong-version
check "a program from another Kirby version" "71" "$code"
check_contains "says so" "different version of Kirby" "$err"

head -c $((size - 5)) damaged-base >cut-short
chmod +x cut-short
capture ./cut-short
check "a cut off trailer" "64" "$code"

echo
echo "Total: $((PASS + FAIL)) | Passed: $PASS | Failed: $FAIL"

[[ $FAIL -eq 0 ]]
