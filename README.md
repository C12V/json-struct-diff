# json-struct-diff

CLI em C++20 para comparacao estrutural de documentos JSON (RFC 8259), geracao e aplicacao de patches RFC 6902 e verificacao de contratos de API em pipelines de CI.

## Compilacao e testes

```bash
make
make test
```

## Subcomandos

### `diff`

Compara dois arquivos JSON e imprime um array de operacoes RFC 6902 (`add`, `remove`, `replace`, `test`) usando JSON Pointer RFC 6901 (`~0` para `~` e `~1` para `/`).

```bash
./build/json-struct-diff diff expected.json actual.json \
  --ignore "/meta/*" \
  --ignore "**/updated_at" \
  --array-key id \
  --with-test \
  --pretty
```

Codigos de saida:
- `0`: nenhuma diferenca encontrada (apos aplicar `--ignore`).
- `1`: diferencas encontradas; patch emitido em stdout.
- `2`: erro de sintaxe JSON (com linha e coluna), I/O ou argumento invalido.

### `check`

Mesmo comportamento de comparacao e codigos de saida do `diff`, sem emitir o patch em stdout. Indicado para gates de CI:

```bash
./build/json-struct-diff check contracts/v1.json build/response.json \
  --ignore "/request_id" \
  --ignore "**/timestamp" \
  --array-key sku
```

### `patch`

Aplica um patch RFC 6902 a um documento base. Operacoes `test` falham com codigo `1` quando o valor atual ou o tipo nao coincidem.

```bash
./build/json-struct-diff patch base.json update.patch.json --pretty
```

## Regras de comparacao

- Igualdade de objetos independe da ordem das chaves.
- Tipos sao comparados de forma estrita: `1` (int), `1.0` (double), `"1"` (string) e `true` (bool) sao distintos.
- `--array-key <chave>` (ou `--array-key /caminho:chave`) pareia objetos dentro de arrays por chave unica, gerando patches enxutos mesmo quando ha remocao, insercao ou reordenacao, preservando `apply(A, diff(A, B)) == B`.
- `--ignore <glob>` aceita `*` dentro de um segmento, `?` para um caractere e `**` entre multiplos segmentos.
- Escapes Unicode `\uXXXX` e pares substitutos UTF-16 sao decodificados para UTF-8; surrogates isolados, zeros a esquerda e virgulas finais sao rejeitados com linha e coluna.

## Exemplo em GitHub Actions

```yaml
- name: Validar contrato JSON
  run: |
    ./build/json-struct-diff check tests/contract.json out/api_response.json \
      --ignore "/meta/*" \
      --ignore "**/updated_at" \
      --array-key id
```
