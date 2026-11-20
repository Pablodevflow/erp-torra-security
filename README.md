# ERP Torra — Segurança, Permissões e TI (versão Pablo)

Projeto acadêmico (PIM) em C integrado ao PostgreSQL usando libpq.
Esta pasta (`pim-sistema-pablo`) é a minha cópia de trabalho, baseada no projeto do grupo (`PIM_SISTEMA`).

> Nunca escreva a senha do servidor neste arquivo, no código ou no Git.
> Aqui ela aparece como `senha-servidor`.

## Funcionalidades

Já funcionando nesta versão:
- [x] Login com senha armazenada como hash (pgcrypto/bcrypt).
- [x] Verificação de usuário, senha, status da conta e status do funcionário.
- [x] Limite de 3 tentativas de login.
- [x] Perfis e permissões (função `tem_permissao`).
- [x] HOME que mostra só os módulos liberados para o usuário.
- [x] Alteração da própria senha.
- [x] Redefinição de senha pelo administrador.

Previstas (o código já existe na versão do grupo, falta trazer para cá):
- [ ] Cadastro de usuários (com validação de CPF, senha e perfil).
- [ ] Bloqueio, revogação e reativação de usuário.
- [ ] Desligamento de funcionário.
- [ ] Consulta de permissões (as minhas e as de todos os perfis).
- [ ] Logs de acesso e eventos no MongoDB, com consulta por período.
- [ ] Telas de Vendas, Estoque, Compras, Financeiro, RH e Gestão.

## Arquivos

- `01_criar_banco.sql` — cria o banco `erp_torra`.
- `02_schema.sql` — cria extensão, tabelas, relacionamentos, perfis, permissões e usuário admin.
- `main.c` — aplicação em C usando libpq (login + HOME + Manter Senha).
- `README.md` — este guia.

Onde as coisas ficam no meu PC:

| Item | Local |
|------|-------|
| Projeto | `C:\Users\pablo\OneDrive\Documentos\pim-sistema-pablo` |
| Compilador e libpq (MSYS2 UCRT64) | `C:\msys64\ucrt64\bin` |
| Dados do servidor PostgreSQL | `$HOME\pgdata` |
| Programa compilado | `C:\torra\torra.exe` (fora do OneDrive de propósito) |

## 1. Instalar as ferramentas

1. Instalar o MSYS2 (https://www.msys2.org) em `C:\msys64`.
2. Abrir o **MSYS2 UCRT64** e rodar:
   ```
   pacman -S --needed base-devel mingw-w64-ucrt-x86_64-toolchain mingw-w64-ucrt-x86_64-postgresql
   ```
3. Adicionar `C:\msys64\ucrt64\bin` ao **Path** do Windows
   (Variáveis de Ambiente > Path > Editar > Novo) e reabrir o VS Code.
4. Testar: `gcc --version` e `psql --version`.

Por que o PostgreSQL do MSYS2: a instalação do PostgreSQL 18 do Windows deste PC ficou
incompleta (sem serviço do servidor e com o `psql.exe` pedindo uma DLL). O Docker também não
funciona aqui (virtualização desligada). O servidor do MSYS2 resolve os dois problemas.

## 2. Criar o servidor PostgreSQL local (uma vez só)

Rodar no terminal do VS Code, **sem** ser administrador:

```powershell
$pg = "C:\msys64\ucrt64\bin"
Set-Content "$HOME\pgpw.txt" "SENHA_DO_SERVIDOR" -NoNewline
& "$pg\initdb.exe" -D "$HOME\pgdata" -U postgres -A scram-sha-256 -E UTF8 --locale=C --pwfile="$HOME\pgpw.txt"
Remove-Item "$HOME\pgpw.txt"
```

Esse servidor **não liga sozinho** com o Windows. Para ligar (todo dia):

```powershell
& "$pg\pg_ctl.exe" -D "$HOME\pgdata" -l "$HOME\pg.log" start
```

Para desligar:

```powershell
& "$pg\pg_ctl.exe" -D "$HOME\pgdata" stop
```

## 3. Criar o banco

Com o servidor ligado:

```powershell
$psql = "C:\msys64\ucrt64\bin\psql.exe"
$env:PGPASSWORD="SENHA_DO_SERVIDOR"
$env:PGCLIENTENCODING="UTF8"
& $psql -U postgres -h localhost -c "CREATE DATABASE erp_torra;"
& $psql -U postgres -h localhost -d erp_torra -f 02_schema.sql
& $psql -U postgres -h localhost -d erp_torra -c "\dt"
```

O `02_schema.sql` pode ser executado mais de uma vez sem dar erro. Para começar do zero, apague
o banco com `DROP DATABASE erp_torra;` e repita os passos.

## 4. Configurar a conexão

No `main.c` a conexão é:

```c
#define DB_CONNINFO "host=localhost port=5432 dbname=erp_torra user=postgres"
```

A senha **não** fica no código: a libpq lê a variável de ambiente `PGPASSWORD`, que eu defino
no terminal antes de rodar (`$env:PGPASSWORD="SENHA_DO_SERVIDOR"`).

## 5. Compilar e rodar

```powershell
$env:Path += ";C:\msys64\ucrt64\bin"
gcc main.c -o C:\torra\torra.exe -lpq
$env:PGPASSWORD="SENHA_DO_SERVIDOR"
C:\torra\torra.exe
```

- O `-lpq` no final é obrigatório. Sem ele aparece `undefined reference to PQclear`.
- O executável vai para `C:\torra` porque o Windows bloqueia `.exe` novo dentro da pasta do OneDrive.
- O programa já coloca o console em UTF-8 para os acentos aparecerem certo.

Resumo para todo dia (servidor ligado + programa):

```powershell
$pg = "C:\msys64\ucrt64\bin"
$pg\pg_ctl.exe" -D "$HOME\pgdata" -l "$HOME\pg.log" start
$env:PGPASSWORD="SENHA_DO_SERVIDOR"
C:\torra\torra.exe
```

## 6. Login inicial

Usuário: `admin`

Senha: `admin123`

Trocar a senha em **Módulo Administrativo > Manter Senha > Alterar Senha**.

## 7. Menus

HOME: lista só os módulos que o usuário pode abrir.

| Módulo | Permissão que libera |
|--------|----------------------|
| Administrativo | `USUARIOS_GERENCIAR` |
| Gestão | `RELATORIOS_VISUALIZAR` ou `LOGS_VISUALIZAR` |
| RH | `RH_VISUALIZAR` |
| Estoque | `ESTOQUE_VISUALIZAR`, `ESTOQUE_PRODUTOS_GERENCIAR` ou `ESTOQUE_MINIMO_GERENCIAR` |
| Vendas | `VENDAS_VISUALIZAR` ou `VENDAS_CADASTRAR` |
| Compras | `COMPRAS_VISUALIZAR`, `COMPRAS_EDITAR` ou `COMPRAS_ALERTAS_VISUALIZAR` |
| Contas a Receber / Pagar | `FINANCEIRO_VISUALIZAR` |

Módulo Administrativo:
1. Manter Usuário (em construção)
2. Manter Perfil de Acesso (em construção)
3. Permissões de Acesso (em construção)
4. Manter Senha (alterar a própria / resetar a de outro usuário)
5. Consultar Logs (em construção)

Cada ação do Administrativo confere a permissão de novo ao ser escolhida; sem ela, mostra "Acesso negado".

## 8. Fluxo para demonstrar no PIM

### Teste 1 — Login
1. Entrar como `admin` com a senha correta e mostrar a HOME.
2. Errar a senha 3 vezes e mostrar o bloqueio por tentativas.

### Teste 2 — Troca de senha
1. Em Administrativo > Manter Senha, trocar a senha do `admin`.
2. Sair, entrar com a senha nova e mostrar que a antiga não funciona mais.

### Teste 3 — Permissões (depois de trazer o cadastro de usuário)
1. Cadastrar um usuário com perfil ESTOQUE.
2. Entrar com ele e mostrar que a HOME só exibe o módulo de Estoque.
3. Mostrar que o Administrativo, Vendas e Financeiro não aparecem.

### Teste 4 — Revogação e desligamento (depois de trazer essas telas)
1. Como admin, revogar ou desligar o usuário.
2. Tentar entrar com ele, mesmo com a senha certa: deve ser negado.

### Teste 5 — Logs (depois de ligar o MongoDB)
Consultar os logs e mostrar login realizado, login negado, bloqueio, revogação, cadastro, desligamento e troca de senha.

## 9. Problemas que já aconteceram

| Mensagem | Causa | Solução |
|----------|-------|---------|
| `gcc não é reconhecido` | Terminal novo sem o PATH | `$env:Path += ";C:\msys64\ucrt64\bin"` ou reabrir o VS Code depois de salvar o Path |
| `undefined reference to PQclear` | Faltou `-lpq` | Compilar com `-lpq` |
| `Connection refused` (porta 5432) | Servidor desligado | Comando `pg_ctl ... start` (seção 2) |
| `autenticação falhou` | Senha do servidor errada | Conferir `$env:PGPASSWORD` |
| `Acesso negado` no login do sistema | Senha do usuário errada | Usar `admin` / `admin123` |
| `Uma política de Controle de Aplicativo bloqueou este arquivo` | Windows bloqueia `.exe` novo no OneDrive | Compilar para `C:\torra\torra.exe` |
| `psql.exe` do Windows pede `libwinpthread-1.dll` | Instalação do PostgreSQL 18 do Windows incompleta | Usar o `psql` do MSYS2 |
| `Virtualization support not detected` (Docker) | Virtualização desligada na BIOS | Não usar Docker neste PC |
| Terminal não mostra a resposta dos comandos | Saída do `psql` do Windows quebrada | Usar `C:\msys64\ucrt64\bin\psql.exe` |
| `postmaster.pid` sobrando | Desligamento brusco | Apagar `$HOME\pgdata\postmaster.pid` e ligar de novo |

## 10. Escopo atual e próximos passos

Ordem sugerida:
1. Manter Usuário (listar, cadastrar, bloquear, revogar, reativar), usando as funções do código do grupo.
2. Perfis e Permissões (consulta).
3. Desligar funcionário.
4. Logs no MongoDB.
5. Módulos de Vendas, Estoque, Compras, Financeiro, RH e Gestão.

## 11. Integração com o grupo (log no MongoDB — futuro)

Os eventos de auditoria seguem o contrato do grupo, com os campos: `id_evento`, `sistema_origem`,
`data_hora` (BSON Date), `actor_login`, `setor`, `tipo` e `descricao`. O `id_usuario` é opcional e
local de cada banco; não usar para relacionar usuários entre sistemas.

Para ativar:
- Instalar o driver: `pacman -S mingw-w64-ucrt-x86_64-mongo-c-driver` (no MSYS2 UCRT64).
- Definir a URI como variável de ambiente (`$env:MONGODB_URI`), **nunca** no código nem no Git.
- No Atlas, usar um usuário com `readWrite` só em `erp_auditoria` e liberar o IP da máquina.
- Compilar incluindo as bibliotecas do driver (ver o `.bat` do grupo).

## 12. Observações

- O projeto é uma base acadêmica para demonstrar Segurança, Permissões e TI.
- Para produção seriam necessários: gestão segura de segredos, sessões, TLS e proteção mais forte contra tentativas repetidas.
- Se o projeto for para o GitHub, adicionar ao `.gitignore`: `*.exe`, `pgdata/`, `pg.log` e qualquer arquivo com senha.
- A senha digitada no login aparece na tela. Para ocultar, usar `_getch()` no Windows.
