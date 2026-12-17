# Compilador Zox (`zoxc`)

`zoxc` compila um programa Zox para C e usa o compilador C do sistema para gerar
o binário:

```
script.zo ──zoxc──▶ script.c ──cc──▶ binário
                                ▲
                        libzoxrt.a (runtime)
```

```bash
make                              # zox, zoxc e libzoxrt.a
./zoxc script.zo -o script        # binário nativo
./zoxc script.zo --emit-c out.c   # só o C gerado, para inspecionar
make compiler-test                # compara zox e zoxc em examples/ e tests/unit/
```

A primeira versão desta branch emitia assembly x86-64 (NASM). Foi substituída
porque o assembly só encadeava chamadas ao runtime em C: não havia ganho de
desempenho, e o custo era cuidar à mão de ABI, alinhamento de pilha e
portabilidade.

## Como funciona hoje

O C gerado é o avaliador "desenrolado": para cada nó da AST, `codegen/` emite o
que `eval/` faria ao interpretá-lo, com os mesmos `Environment` quando eles são
necessários, a mesma contagem de referências e os mesmos sinais de controle
(`cf_signal`). O binário se comporta como o interpretador, inclusive em
semântica de valor (copy-on-write) e captura de closures.

| Arquivo | Papel |
|---|---|
| `zoxc.c` | CLI: parse, gera o C, chama `cc` e linka `libzoxrt.a` |
| `codegen/analysis.c` | análises da AST: quem precisa de `Environment`, quem emite sinal, expressões puras, funções globais |
| `codegen/core.c` | escopos estáticos, resolução de nomes, unidades (programa e módulos importados), montagem do arquivo final |
| `codegen/stmt.c` | blocos, `if`/`while`/`for`/`match`, funções (`zd_N`/`zf_N`), tipos, imports |
| `codegen/expr.c` | operandos emprestados, expressões, chamadas, escritas em lugares |
| `zox_rt.h` / `zox_rt.c` | helpers `zrt_*` (os quentes são `static inline`) e o `main()` do binário |
| `libzoxrt.a` | `zox_rt.c` + o interpretador inteiro, menos `main.c` |

### Otimizações feitas

1. **Locais como variáveis C.** Um escopo (corpo de função, `if`, laço, bloco)
   só vira `Environment` de verdade se algo nele precisa: uma função definida
   dentro (a closure captura todos os locais visíveis), `import`, `type`, ou um
   `let` que não roda exatamente uma vez por instância do escopo (condição ou
   incremento de laço, caso de `match`). Os demais guardam seus `let` em
   `RuntimeVal *vN`. Nomes que não são locais estáticos (globais, builtins)
   continuam por `lookup_var` no `Environment` mais próximo.
2. **Operadores sem string.** `zrt_add`, `zrt_lt`, ... inline, com caminho
   rápido número com número; os demais casos caem em `zrt_binop`. Em `?`, `#` e
   `@`, comparações viram `zrt_test_*` e devolvem `int`, sem criar booleano.
3. **Chamadas diretas.** Uma função definida no corpo do programa, com uma só
   declaração do nome em todo o programa e sem `nome = ...`, é chamada por
   `zd_N(ztop, args...)`, sem `FunctionVal`, lista de argumentos nem
   `Environment` de argumentos. Só quando a definição já foi executada naquele
   ponto (recursão, ou chamada textualmente depois da definição); referência
   adiantada usa o caminho genérico.
4. **Sinais de controle estáticos.** `zrt_fn_cf`/`zrt_loop_cf`/`zrt_block_cf` só
   são emitidos depois de instruções que podem gerar sinal
   (`~!!`, `__>`, `_>>`, `!?`); o resto não testa `cf_signal`.
5. **Módulos `.zo` compilados.** Um `import` que, em tempo de compilação,
   resolve para um `.zo` (mesma ordem de busca do interpretador, relativa ao
   diretório onde o `zoxc` roda) vira mais uma unidade no C gerado
   (`zmod_N`), compilada com as mesmas otimizações. O binário não precisa mais
   do `.zo`. Cada `import` roda o módulo num `Environment` próprio, como no
   interpretador, então dois imports do mesmo módulo têm estados separados.
   Módulos embutidos no runtime (`string`, `math`...) continuam vencendo, como
   antes. Imports que não resolvem a um `.zo` agora (`.so`, nome inexistente)
   seguem resolvidos em tempo de execução.
6. **Operandos emprestados.** Variável local ou global lida como operando não
   leva `retain`/`release` quando nada que roda antes do uso pode escrever nela
   (`an_is_pure`). Literais numéricos são constantes estáticas
   (`STATIC_REF`), sem alocação.

O gancho `FunctionVal.compiled` tem a forma
`RuntimeVal *(*)(Environment *closure_env, RuntimeVal **args)`; quem chama
entrega as referências dos argumentos à função.

### Medido (menor de 3 execuções, `-O2`)

| programa | interpretador | compilado | ganho |
|---|---|---|---|
| fib | 0,458 s | 0,033 s | 14x |
| loop | 0,706 s | 0,076 s | 9x |
| lists | 0,497 s | 0,046 s | 11x |
| dicts | 0,099 s | 0,032 s | 3x |
| structs | 0,178 s | 0,026 s | 7x |
| closures | 0,050 s | 0,021 s | 2,4x |

Memória de pico igual ou um pouco menor (2,2 a 2,4 MB contra 2,4 a 2,6 MB).
Antes dessas otimizações o ganho era de 1,1x a 1,2x.

## Estado

- [x] Todos os nós da AST são compilados.
- [x] `examples/`, `tests/unit/` e `tests/compiler/` dão a mesma saída e o mesmo
      status no interpretador e no binário (`bash scripts/test_compiler.sh`).
- [x] C gerado sem erros de memória nem vazamentos próprios sob AddressSanitizer
      (resta o vazamento de 16 bytes do `import math`, que o interpretador também
      tem).
- [x] Locais em C, operadores inline, chamadas diretas, sinais estáticos.

## Próximos passos

1. **Números sem alocação.** Cada resultado aritmético ainda aloca um
   `NumberVal` do pool. Eliminar isso exige mudar a representação de valores do
   runtime (valor com tag em vez de ponteiro para heap), o que mexe no
   interpretador inteiro e nos módulos nativos. Não foi feito por isso.
2. **Módulos nativos** (`lib/*.so`) ainda são carregados com `dlopen` em tempo
   de execução; linká-los estaticamente tornaria o binário autocontido também
   para eles.
3. **LTO / `-flto`** para o compilador C enxergar dentro do interpretador
   (`libzoxrt.a`). Não testado.
4. **Retornos por `goto`** em vez de `do { } while (0)` com `break`, e chamadas
   diretas a funções definidas depois do ponto de uso (hoje caem no caminho
   genérico).

## Limitações conhecidas

- Só Linux: `zoxc` usa `/proc/self/exe`, `fork` e flags de link do GNU ld.
- Mensagens de erro em tempo de execução não trazem linha/coluna do `.zo`.
- `os.args()` no binário começa no nome do binário, não em `zox script.zo`.
- Um `~!!` ou `__>` solto, fora de qualquer laço, que "vaza" um sinal através de
  uma chamada de função, não é reproduzido: o interpretador deixa o sinal
  pendente e ele atinge o laço do chamador; o binário não. Código que usa
  `break`/`continue` só dentro de laços (o uso normal) se comporta igual.
- Módulos `.zo` são lidos na hora da compilação: o `.zo` precisa estar no
  mesmo caminho (relativo ao diretório do `zoxc`) e mudar depois dele não afeta
  o binário. Um módulo com erro de sintaxe falha na compilação, não na execução.
- Quando um nome de função global é redeclarado ou atribuído em qualquer ponto
  do programa, a chamada volta ao caminho genérico (correto, só mais lento).
