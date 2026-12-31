# json-struct-diff

CLI em C++20 para comparação estrutural de documentos JSON (RFC 8259), geração e aplicação de patches RFC 6902 e verificação de contratos de API em pipelines de CI.

## Compilação e testes

```bash
make
make test
```

## Subcomandos

### `diff`

Compara dois arquivos JSON e imprime um array de operações RFC 6902 (`add`, `remove`, `replace`, `test`) usando JSON Pointer RFC 6901 (`~0` para `~` e `~1` para `/`).

```bash
./build/json-struct-diff diff expected.json actual.json \
  --ignore "/meta/*" \
  --ignore "**/updated_at" \
  --array-key id \
  --with-test \
  --pretty
```

Códigos de saída:
- `0`: nenhuma diferença encontrada (após aplicar `--ignore`).
- `1`: diferenças encontradas; patch emitido em stdout.
- `2`: erro de sintaxe JSON (com linha e coluna), I/O ou argumento inválido.

### `check`

Mesmo comportamento de comparação e códigos de saída do `diff`, sem emitir o patch em stdout. Indicado para gates de CI:

```bash
./build/json-struct-diff check contracts/v1.json build/response.json \
  --ignore "/request_id" \
  --ignore "**/timestamp" \
  --array-key sku
```

### `patch`

Aplica um patch RFC 6902 a um documento base. Operações `test` falham com código `1` quando o valor atual ou o tipo não coincidem.

```bash
./build/json-struct-diff patch base.json update.patch.json --pretty
```

## Regras de comparação

- Igualdade de objetos independe da ordem das chaves.
- Tipos são comparados de forma estrita: `1` (int), `1.0` (double), `"1"` (string) e `true` (bool) são distintos.
- `--array-key <chave>` (ou `--array-key /caminho:chave`) pareia objetos dentro de arrays por chave única, gerando patches enxutos mesmo quando ha remoção, inserção ou reordenacao, preservando `apply(A, diff(A, B)) == B`.
- `--ignore <glob>` aceita `*` dentro de um segmento, `?` para um caractere e `**` entre múltiplos segmentos.
- Escapes Unicode `\uXXXX` e pares substitutos UTF-16 são decodificados para UTF-8; surrogates isolados, zeros a esquerda e virgulas finais são rejeitados com linha e coluna.

## Exemplo em GitHub Actions

```yaml
- name: Validar contrato JSON
  run: |
    ./build/json-struct-diff check tests/contract.json out/api_response.json \
      --ignore "/meta/*" \
      --ignore "**/updated_at" \
      --array-key id
```
