# The version changes with every release.
s/^kirby +[0-9][0-9.]*$/kirby <version>/

# The stdlib cache file holds the version and the folder it is written in, so
# the length of the answer that names it changes too. The header sits at the end
# of the line before the answer, and each header line ends with a carriage
# return, so the three lines are joined to reach it.
/Content-Length: [0-9]+.$/{
N
N
s#Content-Length: [0-9]+(.\n.\n\{.*"uri":"file://[^"]*/stdlib-[^"/]*\.krb")#Content-Length: <length>\1#
}
s#"uri":"file://[^"]*/stdlib-[^"/]*\.krb"#"uri":"<stdlib cache file>"#g
