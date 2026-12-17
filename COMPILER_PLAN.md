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
make compiler-test-lto            # mesma suíte, com runtime e binários em LTO
```

A primeira versão desta branch emitia assembly x86-64 (NASM). Foi substituída
porque o assembly só encadeava chamadas ao runtime em C: não havia ganho de
desempenho, e o custo era cuidar à mão de ABI, alinhamento de pilha e
portabilidade.

## Como funciona hoje

O C gerado é o avaliador "desenrolado": para cada nó da AST, `src/codegen/` emite o
que `src/eval/` faria ao interpretá-lo, com os mesmos `Environment` quando eles são
necessários, a mesma contagem de referências e os mesmos sinais de controle
(`cf_signal`). O binário se comporta como o interpretador, inclusive em
semântica de valor (copy-on-write) e captura de closures.

| Arquivo | Papel |
|---|---|
| `src/zoxc.c` | CLI: parse, gera o C, chama `cc` e linka `libzoxrt.a` |
| `src/codegen/analysis.c` | análises da AST: quem precisa de `Environment`, quem emite sinal, expressões puras, funções globais |
| `src/codegen/core.c` | escopos estáticos, resolução de nomes, unidades (programa e módulos importados), montagem do arquivo final |
| `src/codegen/stmt.c` | blocos, `if`/`while`/`for`/`match`, funções (`zd_N`/`zf_N`), tipos, imports |
| `src/codegen/expr.c` | operandos emprestados, expressões, chamadas, escritas em lugares |
| `src/zox_rt.h` / `src/zox_rt.c` | helpers `zrt_*` (os quentes são `static inline`) e o `main()` do binário |
| `libzoxrt.a` | `src/zox_rt.c` + o interpretador inteiro, menos `src/main.c` |

### Otimizações feitas

1. **Locais como variáveis C.** Um escopo (corpo de função, `if`, laço, bloco)
   só vira `Environment` de verdade se algo nele precisa: uma função definida
   dentro (a closure captura todos os locais visíveis), `import`, `type`, ou um
   `let` que não roda exatamente uma vez por instância do escopo (condição ou
   incremento de laço, caso de `match`). Os demais guardam seus `let` em
   `ZoxVal vN`. Nomes que não são locais estáticos (globais, builtins)
   continuam por `lookup_var` no `Environment` mais próximo.
2. **Operadores sem string.** `zrt_add`, `zrt_lt`, ... inline, com caminho
   rápido número com número; os demais casos caem em `zrt_binop`. Em `?`, `#` e
   `@`, comparações viram `zrt_test_*` e devolvem `int`, sem criar booleano.
3. **Chamadas diretas (inclusive referências adiantadas).** Uma função definida
   no corpo do programa, com uma só declaração do nome em todo o programa e sem
   `nome = ...`, recebe protótipo antecipado e é chamada por `zd_N(ztop, args...)`,
   sem `FunctionVal`, lista de argumentos nem `Environment` de argumentos. Para
   chamadas a funções definidas mais adiante no arquivo (como recursão mútua),
   o compilador emite chamada direta sem guarda quando nenhum comando
   intermediário pode executar código de usuário, ou guarda por `zdef_N` no
   programa principal para preservar erros e ordem de avaliação caso a chamada
   ocorra antes da definição.
4. **Análise de sinais de controle e retornos por `goto`.** Blocos e `match`
   usam rótulos com `goto` (`zb_N`, `zm_N`, `zret_N`) em vez de `do { } while (0)`
   com `break`. Em posição de comando dentro de funções e blocos escopados,
   `_>>`, `_>>@` e `_>>!` limpam os escopos internos e saltam direto para
   `zret_N`, sem passar por `cf_signal`/`cf_return_val`. Chamadas e imports
   também podem deixar sinais pendentes: o primeiro comando de um bloco
   verifica sinais herdados (inclusive de argumentos), e comandos posteriores
   sem efeito de controle dispensam a verificação. Laços consomem
   `break`/`continue`, e blocos escopados capturam retornos mesmo quando o
   sinal veio de fora.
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
   (`an_is_pure`). Literais numéricos são imediatos em `ZoxVal` e literais de
   string são objetos estáticos (`STATIC_REF`), sem alocação.

O gancho `FunctionVal.compiled` tem a forma
`ZoxVal (*)(Environment *closure_env, ZoxVal *args)`; quem chama
entrega as referências dos argumentos à função.

### Medição anterior às posições de erro (menor de 3 execuções, `-O2`)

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
      e Valgrind (incluindo `tests/unit/math_module.zo`).
- [x] Locais em C, operadores inline, chamadas diretas (incluindo referências
      adiantadas), sinais estáticos e retornos/saídas de bloco por `goto`.
- [x] Arquivo, linha e coluna nos erros do código compilado, inclusive em
      funções de módulos importados; mensagens e posições comparadas às do
      interpretador nos testes de diagnóstico.
- [x] Posições preservadas no cache da AST. O formato `.zoxc` passou de 1 para
      2; caches anteriores são descartados e regenerados automaticamente.
- [x] `break`/`continue` atravessando chamadas diretas, indiretas, closures e
      argumentos, com saída esperada além da comparação entre os dois modos.
- [x] LTO opcional: `make runtime-lto`, `zoxc --lto` e suíte de equivalência.

### Como testar LTO

```bash
make all runtime-lto
./zoxc script.zo -o script --lto
make compiler-test-lto
python3 scripts/bench_compiler_lto.py --runs 7 --output build/compiler-lto.json
```

O runtime normal continua em `libzoxrt.a`; o runtime com `-flto` fica em
`libzoxrt_lto.a`. A flag é aplicada tanto ao runtime quanto à compilação e
linkedição do C gerado. Use o mesmo compilador C nas duas etapas. Com CMake,
`-DZOX_BUILD_LTO_RUNTIME=ON` habilita o segundo runtime, verificando suporte a IPO.

O benchmark compara a saída dos dois binários à do interpretador, faz um
aquecimento e alterna a ordem de execução antes de calcular as medianas. O JSON
inclui amostras, versão do compilador, tempos de compilação e tamanhos dos binários.

### LTO: medição local

AMD Ryzen 5 7600X3D, Linux x86-64, GCC 16.2.1, `-O2`, mediana de 7 execuções.
As cargas estão no script acima; os tempos incluem a inicialização do processo.

| programa | normal (ms) | LTO (ms) | ganho |
|---|---:|---:|---:|
| fib | 120,90 | 86,85 | 1,39x |
| loop | 104,63 | 73,10 | 1,43x |
| lists | 92,01 | 82,15 | 1,12x |
| dicts | 187,65 | 154,16 | 1,22x |
| structs | 90,92 | 71,74 | 1,27x |
| closures | 147,32 | 125,81 | 1,17x |

A compilação de cada programa passou de 0,06–0,09 s para 1,44–1,47 s, sem
contar a construção inicial do runtime. Os binários cresceram aproximadamente
10–12%. Por isso, LTO permanece opcional; os ganhos dependem do programa e da
máquina.

Validação desta etapa: 59 programas de equivalência, 18 verificações de
diagnóstico/controle e 3 suítes de bibliotecas nativas passaram nos modos normal
e LTO. Valgrind não encontrou erros nem vazamentos nos 6 cenários de funções,
módulos e escopos (interpretados e compilados). A suíte geral mantém a falha
intencional do exemplo `framework_demo`. Após a reorganização em `src/`, o build
Release com CMake 4.3.0 também passou pelos mesmos 59 programas, 18 verificações
de diagnóstico/controle e 3 suítes de bibliotecas, com e sem LTO. O runtime LTO
foi construído com IPO (`-flto=auto -fno-fat-lto-objects`).

## Próximos passos

1. **Números sem alocação.** Cada resultado aritmético ainda aloca um
   `NumberVal` do pool. Eliminar isso exige mudar a representação de valores do
   runtime (valor com tag em vez de ponteiro para heap), o que mexe no
   interpretador inteiro e nos módulos nativos. Não foi feito por isso.
2. **Módulos nativos** (`lib/*.so`) ainda são carregados com `dlopen` em tempo
   de execução; linká-los estaticamente tornaria o binário autocontido também
   para eles.

## Limitações conhecidas

- Só Linux: `zoxc` usa `/proc/self/exe`, `fork` e flags de link do GNU ld.
- `os.args()` no binário começa no nome do binário, não em `zox script.zo`.
  Esse comportamento segue `argv` nativo e foi mantido; argumentos fornecidos
  ao executável são preservados, inclusive os que contêm espaços.
- Módulos `.zo` são lidos na hora da compilação: o `.zo` precisa estar no
  mesmo caminho (relativo ao diretório do `zoxc`) e mudar depois dele não afeta
  o binário. Um módulo com erro de sintaxe falha na compilação, não na execução.
- Quando um nome de função global é redeclarado ou atribuído em qualquer ponto
  do programa, a chamada volta ao caminho genérico (correto, só mais lento).
