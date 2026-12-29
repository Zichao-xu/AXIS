# E059 — File licenses and size accounting

The [D022](../decisions/D022-license-scope.md) source headers add 16 lines
to the protocol count and 120 to the total, including the 16. Existing
headers were replaced in place. The previous one-line protocol margin
and the iOS count are unchanged. Run `make check` and `reuse lint`.

The SDK stages license texts under `LICENSES/` and upstream notices under
`notices/` so both sets remain separate on case-insensitive filesystems.
These checks verify metadata and file contents. They do not establish
permission to distribute a particular binary.
