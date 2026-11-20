/*
 * ERP Torra - Seguranca, Permissoes e TI
 *
 * COMPILAR (sem MongoDB; os logs vao para a tabela log_acesso do PostgreSQL):
 *     gcc main.c -o C:/torra/torra.exe -lpq
 *
 * COMPILAR (com MongoDB, igual ao projeto do grupo; precisa do driver e da MONGODB_URI):
 *     gcc main.c -DUSE_MONGO -o C:/torra/torra.exe -lpq <bibliotecas do mongo-c-driver>
 *
 * ANTES DE EXECUTAR (PowerShell):  $env:PGPASSWORD="senha_do_servidor"
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>


#include <libpq-fe.h>

#ifdef USE_MONGO
#include <mongoc/mongoc.h>
#endif

#ifdef _WIN32
#include <windows.h>
#include <conio.h>
#endif

/* A senha NAO fica no codigo: a libpq le a variavel de ambiente PGPASSWORD. */
#define DB_CONNINFO "host=localhost port=5432 dbname=erp_torra user=postgres"

/* =====================================================================
 *  QUADRO DE PROGRESSO DO MODULO ADMINISTRATIVO
 *  1 = pronto  -> aparece [✅] no menu
 *  0 = falta programar -> aparece [❎] e a tela mostra "em construcao"
 *  Quando for programar uma funcao na mao, troque o 0 por 1 aqui.
 * ===================================================================== */
#define F_LISTAR_USUARIOS    1
#define F_CADASTRAR_USUARIO  1
#define F_CONSULTAR_USUARIO  1
#define F_CONSULTAR_SOLICITACOES 1
#define F_BLOQUEAR_USUARIO   1
#define F_REATIVAR_USUARIO   1
#define F_LISTAR_PERFIS      1
#define F_ASSOCIAR_MODULO    1
#define F_LISTAR_PERMISSOES  1
#define F_CONCEDER_ACESSO    1
#define F_REVOGAR_ACESSO     1
#define F_ALTERAR_SENHA      1
#define F_RESETAR_SENHA      1
#define F_FILTRAR_LOGS       1

static PGconn *conn = NULL;
static int usuario_logado = 0;
static char login_logado[100];

#ifdef USE_MONGO
static mongoc_client_t *mongo_client = NULL;
static mongoc_collection_t *log_collection = NULL;
#endif

/* =====================================================================
 *  TELA E ENTRADA DE DADOS
 * ===================================================================== */
static void limpar_tela(void) {
#ifdef _WIN32
    system("cls");
#else
    system("clear");
#endif
}

static void pausa(void) {
    printf("\nPressione ENTER para continuar...");
    getchar();
}

static void aviso(const char *mensagem) {
    printf("%s\n", mensagem);
    pausa();
}

/* Toda tela nova comeca aqui: limpa o terminal e mostra o cabecalho. */
static void tela(const char *titulo) {
    limpar_tela();
    printf("========================================\n");
    printf("  ERP TORRA - %s\n", titulo);
    printf("========================================\n");
    if (login_logado[0]) printf("Usuário: %s\n", login_logado);
    printf("\n");
}

static const char *marca(int feito) {
    (void)feito;
    return "";
}

static void item(int feito, const char *nome) {
    printf("     %s %s\n", marca(feito), nome);
}

static void ler_string(const char *msg, char *dest, size_t tam) {
    printf("%s", msg);
    if (fgets(dest, (int)tam, stdin)) {
        if (strchr(dest, '\n') == NULL) {
            int c;
            while ((c = getchar()) != '\n' && c != EOF) {
            }
        }
        dest[strcspn(dest, "\n")] = '\0';
    } else {
        dest[0] = '\0';
        if (feof(stdin)) exit(0);   /* entrada encerrada (Ctrl+Z / Ctrl+D): fecha o programa */
    }
}

static int ler_inteiro(const char *msg, int *valor) {
    char buffer[32];
    ler_string(msg, buffer, sizeof(buffer));
    char *fim = NULL;
    long numero = strtol(buffer, &fim, 10);
    if (fim == buffer || *fim != '\0') return 0;
    *valor = (int)numero;
    return 1;
}

/* Senha: no Windows mostra * enquanto digita. Aceita caracteres ASCII. */
static void ler_senha(const char *msg, char *dest, size_t tam) {
#ifdef _WIN32
    size_t n = 0;
    int c;
    printf("%s", msg);
    fflush(stdout);
    while ((c = _getch()) != '\r' && c != '\n') {
        if (c == '\b') {
            if (n > 0) { n--; printf("\b \b"); }
        } else if (c == 3) {
            exit(1);
        } else if (c == 0 || c == 224) {
            _getch();
        } else if (n + 1 < tam && c >= 32 && c < 127) {
            dest[n++] = (char)c;
            printf("*");
        }
    }
    dest[n] = '\0';
    printf("\n");
#else
    ler_string(msg, dest, tam);
#endif
}

static void aparar(char *s) {
    size_t n = strlen(s), i = 0;
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static void maiusculas(char *texto) {
    for (int i = 0; texto[i] != '\0'; i++)
        texto[i] = (char)toupper((unsigned char)texto[i]);
}

static int cpf_valido(const char *cpf) {
    int soma, resto, digito1, digito2;
    if (strlen(cpf) != 11) return 0;
    for (int i = 0; i < 11; i++)
        if (!isdigit((unsigned char)cpf[i])) return 0;

    /* CPFs com todos os dígitos iguais não são válidos. */
    for (int i = 1; i < 11; i++)
        if (cpf[i] != cpf[0]) break;
        else if (i == 10) return 0;

    soma = 0;
    for (int i = 0; i < 9; i++) soma += (cpf[i] - '0') * (10 - i);
    resto = soma % 11;
    digito1 = resto < 2 ? 0 : 11 - resto;
    if (cpf[9] - '0' != digito1) return 0;

    soma = 0;
    for (int i = 0; i < 10; i++) soma += (cpf[i] - '0') * (11 - i);
    resto = soma % 11;
    digito2 = resto < 2 ? 0 : 11 - resto;
    return cpf[10] - '0' == digito2;
}

static void formatar_cpf(const char *cpf, char *formatado, size_t tamanho) {
    snprintf(formatado, tamanho, "%.3s.%.3s.%.3s-%.2s", cpf, cpf + 3, cpf + 6, cpf + 9);
}

/*
 * Aceita SOMENTE letras (A-Z, a-z e letras acentuadas em UTF-8).
 * Rejeita numeros, simbolos e pontuacao. Espaco so se permite_espaco = 1.
 */
static int so_letras(const char *t, int permite_espaco) {
    int tem_letra = 0;
    for (size_t i = 0; t[i] != '\0'; i++) {
        unsigned char c = (unsigned char)t[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) { tem_letra = 1; continue; }
        if (c == ' ' && permite_espaco) continue;
        if (c == 0xC3 && t[i + 1] != '\0') {          /* a-u acentuadas: U+00C0 a U+00FF */
            unsigned char d = (unsigned char)t[i + 1];
            if (d >= 0x80 && d <= 0xBF && d != 0x97 && d != 0xB7) { i++; tem_letra = 1; continue; }
        }
        return 0;
    }
    return tem_letra;
}

/* Converte DD/MM/AAAA em AAAA-MM-DD, conferindo se a data existe. */
static int data_br_para_iso(const char *t, char *iso, size_t n) {
    int d, m, a;
    char extra;
    static const int dias_mes[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (strlen(t) != 10 || sscanf(t, "%2d/%2d/%4d%c", &d, &m, &a, &extra) != 3) return 0;
    if (a < 1900 || m < 1 || m > 12 || d < 1) return 0;
    int max = dias_mes[m - 1];
    if (m == 2 && ((a % 4 == 0 && a % 100 != 0) || a % 400 == 0)) max = 29;
    if (d > max) return 0;
    snprintf(iso, n, "%04d-%02d-%02d", a, m, d);
    return 1;
}

/* =====================================================================
 *  BANCO DE DADOS, PERMISSOES E LOGS
 * ===================================================================== */
static int conectar(void) {
    conn = PQconnectdb(DB_CONNINFO);
    if (PQstatus(conn) != CONNECTION_OK) {
        fprintf(stderr, "Falha na conexão: %s\n", PQerrorMessage(conn));
        PQfinish(conn);
        conn = NULL;
        return 0;
    }
    PQsetClientEncoding(conn, "UTF8");
    PQclear(PQexec(conn, "SET client_min_messages TO WARNING"));   /* sem NOTICE no terminal */
    return 1;
}

/* Tabela extra para "Conceder acesso ao Usuario" (permissao individual). */
static void garantir_tabelas(void) {
    PGresult *r = PQexec(conn,
        "CREATE TABLE IF NOT EXISTS usuario_permissao ("
        " id_usuario INTEGER NOT NULL REFERENCES usuario(id_usuario) ON DELETE CASCADE,"
        " id_permissao INTEGER NOT NULL REFERENCES permissao(id_permissao) ON DELETE CASCADE,"
        " concedido_por INTEGER REFERENCES usuario(id_usuario),"
        " concedido_em TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        " PRIMARY KEY (id_usuario, id_permissao))");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar usuario_permissao: %s", PQerrorMessage(conn));
    PQclear(r);

    r = PQexec(conn, "ALTER TABLE funcionario ADD COLUMN IF NOT EXISTS email VARCHAR(150)");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar o e-mail de funcionario: %s\n", PQerrorMessage(conn));
    PQclear(r);

    r = PQexec(conn,
        "ALTER TABLE usuario ADD COLUMN IF NOT EXISTS tentativas_incorretas INTEGER NOT NULL DEFAULT 0");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar o contador de tentativas: %s\n", PQerrorMessage(conn));
    PQclear(r);

    r = PQexec(conn,
        "CREATE TABLE IF NOT EXISTS cadastro_solicitacao ("
        " numero_solicitacao BIGSERIAL PRIMARY KEY,"
        " cpf VARCHAR(11) NOT NULL,"
        " setor VARCHAR(50) NOT NULL,"
        " perfil VARCHAR(50) NOT NULL,"
        " login VARCHAR(100) NOT NULL,"
        " baixada BOOLEAN NOT NULL DEFAULT FALSE,"
        " status VARCHAR(20) NOT NULL DEFAULT 'EM_ANDAMENTO' CHECK (status IN ('EM_ANDAMENTO','CONCLUIDO','RECUSADO','ERRO')),"
        " id_usuario INTEGER REFERENCES usuario(id_usuario) ON DELETE SET NULL,"
        " criado_em TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        " concluido_em TIMESTAMP"
        ")");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar cadastro_solicitacao: %s\n", PQerrorMessage(conn));
    PQclear(r);

    r = PQexec(conn,
        "ALTER TABLE cadastro_solicitacao ADD COLUMN IF NOT EXISTS baixada BOOLEAN NOT NULL DEFAULT FALSE");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar o status de baixa: %s\n", PQerrorMessage(conn));
    PQclear(r);

    r = PQexec(conn, "ALTER TABLE log_acesso ADD COLUMN IF NOT EXISTS numero_solicitacao BIGINT");
    if (PQresultStatus(r) != PGRES_COMMAND_OK)
        fprintf(stderr, "Aviso: não foi possível preparar numero_solicitacao no log: %s\n", PQerrorMessage(conn));
    PQclear(r);
}

/* O usuario atual tem a permissao? Vale a do perfil OU a concedida individualmente. */
static int tem_permissao(const char *permissao) {
    const char *params[2] = {login_logado, permissao};
    const char *sql =
        "SELECT 1 FROM usuario u "
        "JOIN usuario_perfil up ON up.id_usuario = u.id_usuario "
        "JOIN perfil_permissao pp ON pp.id_perfil = up.id_perfil "
        "JOIN permissao p ON p.id_permissao = pp.id_permissao "
        "WHERE u.login = $1 AND p.nome = $2 AND u.status = 'ATIVO' "
        "UNION ALL "
        "SELECT 1 FROM usuario u "
        "JOIN usuario_permissao upm ON upm.id_usuario = u.id_usuario "
        "JOIN permissao p ON p.id_permissao = upm.id_permissao "
        "WHERE u.login = $1 AND p.nome = $2 AND u.status = 'ATIVO' "
        "LIMIT 1";
    PGresult *res = PQexecParams(conn, sql, 2, NULL, params, NULL, NULL, 0);
    int ok = PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res) > 0;
    PQclear(res);
    return ok;
}

static int tem_alguma_permissao(const char *const permissoes[], size_t total) {
    for (size_t i = 0; i < total; i++)
        if (tem_permissao(permissoes[i])) return 1;
    return 0;
}

#ifdef USE_MONGO
/* ---------- MongoDB (igual ao projeto do grupo) ---------- */
static int conectar_mongodb(void) {
    const char *uri_env = getenv("MONGODB_URI");
    bson_error_t error;
    bson_t comando = BSON_INITIALIZER;
    bson_t resposta = BSON_INITIALIZER;
    bson_t chaves = BSON_INITIALIZER;
    bson_t opcoes = BSON_INITIALIZER;
    bson_t resposta_indice = BSON_INITIALIZER;
    mongoc_index_model_t *modelo_indice = NULL;
    mongoc_index_model_t *modelos[1];
    int ok = 0;

    mongoc_init();
    if (uri_env == NULL || uri_env[0] == '\0') {
        fprintf(stderr, "Defina a variavel de ambiente MONGODB_URI antes de iniciar.\n");
        return 0;
    }
    mongo_client = mongoc_client_new(uri_env);
    if (mongo_client == NULL) {
        fprintf(stderr, "Nao foi possivel criar o cliente MongoDB. Confira MONGODB_URI.\n");
        goto cleanup;
    }
    BSON_APPEND_INT32(&comando, "ping", 1);
    if (!mongoc_client_command_simple(mongo_client, "admin", &comando, NULL, &resposta, &error)) {
        fprintf(stderr, "Falha ao conectar ao MongoDB: %s\n", error.message);
        goto cleanup;
    }
    log_collection = mongoc_client_get_collection(mongo_client, "erp_auditoria", "audit_events");
    if (log_collection == NULL) {
        fprintf(stderr, "Nao foi possivel abrir erp_auditoria.audit_events.\n");
        goto cleanup;
    }
    BSON_APPEND_INT32(&chaves, "id_evento", 1);
    BSON_APPEND_BOOL(&opcoes, "unique", true);
    BSON_APPEND_UTF8(&opcoes, "name", "uq_audit_events_id_evento");
    modelo_indice = mongoc_index_model_new(&chaves, &opcoes);
    if (modelo_indice == NULL) {
        fprintf(stderr, "Nao foi possivel preparar o indice de auditoria.\n");
        goto cleanup;
    }
    modelos[0] = modelo_indice;
    if (!mongoc_collection_create_indexes_with_opts(log_collection, modelos, 1, NULL, &resposta_indice, &error)) {
        fprintf(stderr, "Falha ao preparar indice id_evento no MongoDB: %s\n", error.message);
        goto cleanup;
    }
    ok = 1;
cleanup:
    if (modelo_indice != NULL) mongoc_index_model_destroy(modelo_indice);
    bson_destroy(&resposta_indice);
    bson_destroy(&opcoes);
    bson_destroy(&chaves);
    bson_destroy(&resposta);
    bson_destroy(&comando);
    return ok;
}

static void desconectar_mongodb(void) {
    if (log_collection != NULL) { mongoc_collection_destroy(log_collection); log_collection = NULL; }
    if (mongo_client != NULL) { mongoc_client_destroy(mongo_client); mongo_client = NULL; }
    mongoc_cleanup();
}

static void registrar_log_mongo(const char *setor, const char *tipo, const char *descricao, const char *ator, long numero_solicitacao) {
    bson_t documento = BSON_INITIALIZER;
    bson_t resposta = BSON_INITIALIZER;
    bson_oid_t oid;
    char id_evento[25];
    bson_error_t error;

    if (log_collection == NULL) {
        fprintf(stderr, "Aviso: MongoDB indisponivel; evento nao registrado.\n");
        bson_destroy(&resposta);
        bson_destroy(&documento);
        return;
    }
    bson_oid_init(&oid, NULL);
    bson_oid_to_string(&oid, id_evento);
    BSON_APPEND_UTF8(&documento, "id_evento", id_evento);
    BSON_APPEND_UTF8(&documento, "sistema_origem", "ERP_TORRA");
    BSON_APPEND_DATE_TIME(&documento, "data_hora", (int64_t)time(NULL) * 1000);
    if (usuario_logado > 0) BSON_APPEND_INT32(&documento, "id_usuario", usuario_logado);
    if (numero_solicitacao > 0) BSON_APPEND_INT64(&documento, "numero_solicitacao", numero_solicitacao);
    if (ator != NULL && ator[0] != '\0') BSON_APPEND_UTF8(&documento, "actor_login", ator);
    BSON_APPEND_UTF8(&documento, "setor", setor);
    BSON_APPEND_UTF8(&documento, "tipo", tipo);
    BSON_APPEND_UTF8(&documento, "descricao", descricao != NULL ? descricao : "");
    if (!mongoc_collection_insert_one(log_collection, &documento, NULL, &resposta, &error))
        fprintf(stderr, "Aviso: falha ao registrar log no MongoDB: %s\n", error.message);
    bson_destroy(&resposta);
    bson_destroy(&documento);
}

static int data_local_para_epoch(const char *texto, int dia_seguinte, int64_t *ms) {
    int ano, mes, dia;
    struct tm data = {0};
    time_t instante;
    char extra;
    if (strlen(texto) != 10 || sscanf(texto, "%2d/%2d/%4d%c", &dia, &mes, &ano, &extra) != 3) return 0;
    data.tm_year = ano - 1900; data.tm_mon = mes - 1; data.tm_mday = dia; data.tm_isdst = -1;
    if (dia_seguinte) data.tm_mday++;
    instante = mktime(&data);
    if (instante == (time_t)-1) return 0;
    *ms = (int64_t)instante * 1000;
    return 1;
}

static const char *campo_texto(const bson_t *documento, const char *campo) {
    bson_iter_t iter;
    if (bson_iter_init_find(&iter, documento, campo) && BSON_ITER_HOLDS_UTF8(&iter))
        return bson_iter_utf8(&iter, NULL);
    return "";
}

static void consultar_logs_mongo(const char *inicio, const char *fim, const char *usuario, const char *setor) {
    int64_t inicio_ms, fim_ms;
    bson_t filtro = BSON_INITIALIZER, faixa = BSON_INITIALIZER;
    bson_t opcoes = BSON_INITIALIZER, ordem = BSON_INITIALIZER;
    bson_error_t error;
    mongoc_cursor_t *cursor;
    const bson_t *documento;
    int total = 0;

    if (!data_local_para_epoch(inicio, 0, &inicio_ms) || !data_local_para_epoch(fim, 1, &fim_ms)) {
        printf("Datas inválidas.\n");
        return;
    }
    BSON_APPEND_DATE_TIME(&faixa, "$gte", inicio_ms);
    BSON_APPEND_DATE_TIME(&faixa, "$lt", fim_ms);
    BSON_APPEND_DOCUMENT(&filtro, "data_hora", &faixa);
    if (usuario[0] != '\0') BSON_APPEND_UTF8(&filtro, "actor_login", usuario);
    if (setor[0] != '\0') BSON_APPEND_UTF8(&filtro, "setor", setor);
    BSON_APPEND_INT32(&ordem, "data_hora", -1);
    BSON_APPEND_DOCUMENT(&opcoes, "sort", &ordem);
    BSON_APPEND_INT64(&opcoes, "limit", 500);
    cursor = mongoc_collection_find_with_opts(log_collection, &filtro, &opcoes, NULL);
    printf("\n%-20s %-16s %-14s %-18s %s\n", "DATA/HORA", "LOGIN", "SETOR", "TIPO", "DESCRIÇÃO");
    printf("------------------------------------------------------------------------------------------\n");
    while (mongoc_cursor_next(cursor, &documento)) {
        bson_iter_t iter;
        char data_formatada[24] = "-";
        if (bson_iter_init_find(&iter, documento, "data_hora") && BSON_ITER_HOLDS_DATE_TIME(&iter)) {
            time_t segundos = (time_t)(bson_iter_date_time(&iter) / 1000);
            struct tm utc;
#ifdef _WIN32
            if (gmtime_s(&utc, &segundos) == 0)
#else
            if (gmtime_r(&segundos, &utc) != NULL)
#endif
                strftime(data_formatada, sizeof(data_formatada), "%Y-%m-%d %H:%M:%S", &utc);
        }
        const char *ator = campo_texto(documento, "actor_login");
        printf("%-20s %-16s %-14s %-18s %s\n", data_formatada, ator[0] ? ator : "-",
               campo_texto(documento, "setor"), campo_texto(documento, "tipo"),
               campo_texto(documento, "descricao"));
        total++;
    }
    if (mongoc_cursor_error(cursor, &error)) fprintf(stderr, "Falha ao consultar logs no MongoDB: %s\n", error.message);
    else if (total == 0) printf("Nenhum log encontrado no período informado.\n");
    mongoc_cursor_destroy(cursor);
    bson_destroy(&ordem); bson_destroy(&opcoes); bson_destroy(&faixa); bson_destroy(&filtro);
}
#endif /* USE_MONGO */

/* Registra um evento: no MongoDB (se compilado com USE_MONGO) ou na tabela log_acesso. */
static void registrar_log_com_ator_solicitacao(const char *setor, const char *tipo, const char *descricao,
                                               const char *ator, long numero_solicitacao) {
#ifdef USE_MONGO
    registrar_log_mongo(setor, tipo, descricao, ator, numero_solicitacao);
#else
    static int avisou = 0;
    char uid[16];
    snprintf(uid, sizeof(uid), "%d", usuario_logado);
    char numero[32];
    snprintf(numero, sizeof(numero), "%ld", numero_solicitacao);
    const char *p[6] = {ator != NULL ? ator : "", setor, tipo, descricao != NULL ? descricao : "",
                        usuario_logado > 0 ? uid : NULL, numero_solicitacao > 0 ? numero : NULL};
    PGresult *r = PQexecParams(conn,
        "INSERT INTO log_acesso(id_evento,sistema_origem,data_hora,id_usuario,actor_login,setor,tipo,descricao,numero_solicitacao) "
        "VALUES(gen_random_uuid(),'ERP_TORRA',CURRENT_TIMESTAMP,$5::integer,NULLIF($1,''),$2,$3,$4,$6::bigint)",
        6, NULL, p, NULL, NULL, 0);
    if (PQresultStatus(r) != PGRES_COMMAND_OK && !avisou) {
        avisou = 1;
        fprintf(stderr, "Aviso: não foi possível gravar o log: %s", PQerrorMessage(conn));
    }
    PQclear(r);
#endif
}

static void registrar_log_com_ator(const char *setor, const char *tipo, const char *descricao, const char *ator) {
    registrar_log_com_ator_solicitacao(setor, tipo, descricao, ator, 0);
}

static void registrar_log_cadastro(long numero_solicitacao, const char *descricao) {
    registrar_log_com_ator_solicitacao("SEGURANCA", "CADASTRO_USUARIO", descricao,
                                       login_logado, numero_solicitacao);
}

static void registrar_log(const char *setor, const char *tipo, const char *descricao) {
    registrar_log_com_ator(setor, tipo, descricao, login_logado);
}

static int executar_atualizacao(const char *sql, int n, const char *const *params) {
    PGresult *res = PQexecParams(conn, sql, n, NULL, params, NULL, NULL, 0);
    int ok = PQresultStatus(res) == PGRES_TUPLES_OK || PQresultStatus(res) == PGRES_COMMAND_OK;
    if (!ok) printf("Falha na operação: %s\n", PQerrorMessage(conn));
    PQclear(res);
    return ok;
}

/* Confere a permissao; se faltar, mostra "acesso negado", registra no log e pausa. */
static int exige(const char *permissao, const char *acao) {
    if (tem_permissao(permissao)) return 1;
    char descricao[160];
    snprintf(descricao, sizeof(descricao), "Acesso negado: %s", acao);
    registrar_log("SEGURANCA", "ACESSO_NEGADO", descricao);
    printf("Acesso negado: %s.\n", acao);
    pausa();
    return 0;
}

/* Abre uma tela: limpa, mostra o titulo e roda a funcao (ou avisa que falta programar). */
static void executar(int feito, const char *titulo, void (*funcao)(void)) {
    tela(titulo);
    if (!feito) {
        printf("%s Esta função ainda não foi programada.\n", marca(0));
    } else {
        funcao();
    }
    pausa();
}

static int usuario_existe(int id) {
    char id_str[16];
    snprintf(id_str, sizeof(id_str), "%d", id);
    const char *p[1] = {id_str};
    PGresult *r = PQexecParams(conn, "SELECT 1 FROM usuario WHERE id_usuario=$1::integer",
                               1, NULL, p, NULL, NULL, 0);
    int ok = PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) > 0;
    PQclear(r);
    return ok;
}

/* =====================================================================
 *  LOGIN E SENHA
 * ===================================================================== */
/* Retorna 1 = entrou, 0 = dados invalidos, -1 = usuario pediu para sair. */
static int login(void) {
    char usuario[100], senha[100];
    ler_string("Usuário (ou 'sair' para fechar): ", usuario, sizeof(usuario));
    if (strcmp(usuario, "sair") == 0) return -1;
    ler_senha("Senha: ", senha, sizeof(senha));

    const char *conta_params[1] = {usuario};
    PGresult *res = PQexecParams(conn,
        "SELECT u.id_usuario, u.login, u.status, f.status, u.tentativas_incorretas "
        "FROM usuario u JOIN funcionario f ON f.id_funcionario=u.id_funcionario "
        "WHERE u.login=$1", 1, NULL, conta_params, NULL, NULL, 0);

    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "Erro no login: %s\n", PQerrorMessage(conn));
        PQclear(res);
        return 0;
    }
    if (PQntuples(res) == 0) {
        PQclear(res);
        printf("\nUsuário ou senha inválidos.\n");
        return 0;
    }

    const char *status_usuario = PQgetvalue(res, 0, 2);
    const char *status_funcionario = PQgetvalue(res, 0, 3);
    if (strcmp(status_usuario, "BLOQUEADO") == 0) {
        printf("\nConta bloqueada após 3 tentativas incorretas. Procure um usuário autorizado para reativá-la.\n");
        PQclear(res);
        return 0;
    }
    if (strcmp(status_usuario, "REVOGADO") == 0 || strcmp(status_funcionario, "ATIVO") != 0) {
        printf("\nAcesso impedido: a conta ou o funcionário não está ativo.\n");
        PQclear(res);
        return 0;
    }

    const char *credenciais[2] = {usuario, senha};
    PGresult *validacao = PQexecParams(conn,
        "SELECT u.id_usuario, u.login FROM usuario u "
        "WHERE u.login=$1 AND u.senha_hash=crypt($2,u.senha_hash) AND u.status='ATIVO'",
        2, NULL, credenciais, NULL, NULL, 0);
    if (PQresultStatus(validacao) != PGRES_TUPLES_OK) {
        fprintf(stderr, "Erro ao validar senha: %s\n", PQerrorMessage(conn));
        PQclear(validacao);
        PQclear(res);
        return 0;
    }
    if (PQntuples(validacao) == 0) {
        PQclear(validacao);
        int tentativas = atoi(PQgetvalue(res, 0, 4)) + 1;
        const char *falha_params[1] = {usuario};
        PGresult *falha = PQexecParams(conn,
            "UPDATE usuario SET tentativas_incorretas=tentativas_incorretas+1, "
            "status=CASE WHEN tentativas_incorretas+1 >= 3 THEN 'BLOQUEADO' ELSE status END "
            "WHERE login=$1 RETURNING tentativas_incorretas,status",
            1, NULL, falha_params, NULL, NULL, 0);
        int bloqueada = 0;
        if (PQresultStatus(falha) == PGRES_TUPLES_OK && PQntuples(falha) > 0)
            bloqueada = strcmp(PQgetvalue(falha, 0, 1), "BLOQUEADO") == 0;
        PQclear(falha);
        PQclear(res);
        char descricao[220];
        snprintf(descricao, sizeof(descricao),
                 "Senha incorreta para %s; tentativa %d%s", usuario, tentativas,
                 bloqueada ? "; conta bloqueada" : "");
        registrar_log_com_ator("SEGURANCA", bloqueada ? "CONTA_BLOQUEADA" : "LOGIN_NEGADO",
                               descricao, usuario);
        if (bloqueada)
            printf("\nSenha incorreta. A conta foi bloqueada após 3 tentativas.\n");
        else
            printf("\nSenha incorreta. Tentativa %d de 3.\n", tentativas);
        return 0;
    }

    usuario_logado = atoi(PQgetvalue(res, 0, 0));
    strncpy(login_logado, PQgetvalue(validacao, 0, 1), sizeof(login_logado) - 1);
    login_logado[sizeof(login_logado) - 1] = '\0';
    PQclear(validacao);
    PQclear(res);

    const char *pu[1] = {login_logado};
    PGresult *upd = PQexecParams(conn,
        "UPDATE usuario SET ultimo_acesso=CURRENT_TIMESTAMP, tentativas_incorretas=0 WHERE login=$1",
        1, NULL, pu, NULL, NULL, 0);
    PQclear(upd);
    registrar_log("SEGURANCA", "LOGIN_SUCESSO", "Login realizado com sucesso");
    return 1;
}

/* MANTER SENHA > Alterar Senha (de si mesmo) */
static void alterar_senha(void) {
    char atual[100], nova[100], confirmacao[100];
    ler_senha("Senha atual: ", atual, sizeof(atual));
    ler_senha("Nova senha (mínimo 4 caracteres): ", nova, sizeof(nova));
    ler_senha("Repita a nova senha: ", confirmacao, sizeof(confirmacao));

    if (strlen(nova) < 4) { printf("A nova senha precisa ter pelo menos 4 caracteres.\n"); return; }
    if (strcmp(nova, confirmacao) != 0) { printf("As senhas digitadas não são iguais.\n"); return; }

    const char *params[3] = {nova, login_logado, atual};
    PGresult *res = PQexecParams(conn,
        "UPDATE usuario SET senha_hash = crypt($1, gen_salt('bf')) "
        "WHERE login = $2 AND senha_hash = crypt($3, senha_hash)",
        3, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("Senha alterada com sucesso.\n");
        registrar_log("SEGURANCA", "SENHA_ALTERADA", "Usuário alterou a própria senha");
    } else {
        printf("Não foi possível alterar. Confira a senha atual.\n");
    }
    PQclear(res);
}

/* =====================================================================
 *  MANTER USUARIO
 * ===================================================================== */
static void listar_usuarios(void) {
    PGresult *res = PQexec(conn,
        "SELECT u.login, f.nome, f.setor, COALESCE(f.email, '-'), u.status, f.status "
        "FROM usuario u JOIN funcionario f ON f.id_funcionario = u.id_funcionario "
        "ORDER BY f.nome, u.login");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "%s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    printf("%-20s %-28s %-22s %-32s %-12s %-14s\n",
           "USUÁRIO", "NOME", "SETOR", "E-MAIL", "STATUS USER", "STATUS FUNC.");
    printf("----------------------------------------------------------------------------------------------------------------\n");
    for (int i = 0; i < PQntuples(res); i++)
        printf("%-20s %-28s %-22s %-32s %-12s %-14s\n",
               PQgetvalue(res, i, 0), PQgetvalue(res, i, 1), PQgetvalue(res, i, 2),
               PQgetvalue(res, i, 3), PQgetvalue(res, i, 4), PQgetvalue(res, i, 5));
    PQclear(res);
}

/* Consulta detalhada: cada usuário é exibido em um bloco vertical. */
static void consultar_usuario(void) {
    PGresult *res = PQexec(conn,
        "SELECT u.login, f.nome, f.setor, COALESCE(f.email, '-') "
        "FROM usuario u JOIN funcionario f ON f.id_funcionario=u.id_funcionario "
        "ORDER BY f.nome, u.login");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "Erro ao consultar usuários: %s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    if (PQntuples(res) == 0) {
        printf("Nenhum usuário cadastrado.\n");
        PQclear(res);
        return;
    }
    for (int i = 0; i < PQntuples(res); i++) {
        printf("Usuário %d\n", i + 1);
        printf("Login: %s\n", PQgetvalue(res, i, 0));
        printf("Nome: %s\n", PQgetvalue(res, i, 1));
        printf("Setor: %s\n", PQgetvalue(res, i, 2));
        printf("E-mail: %s\n", PQgetvalue(res, i, 3));
        if (i + 1 < PQntuples(res)) printf("\n------------------------------\n\n");
    }
    PQclear(res);
}

/* Exibe todas as solicitações de cadastro e identifica as pendentes. */
static void consultar_solicitacoes_cadastro(void) {
    PGresult *res = PQexec(conn,
        "SELECT numero_solicitacao, login, "
        "CASE WHEN baixada THEN 'Baixada' ELSE 'Pendente' END "
        "FROM cadastro_solicitacao ORDER BY numero_solicitacao");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "Erro ao consultar solicitações: %s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    if (PQntuples(res) == 0) {
        printf("Nenhuma solicitação de cadastro realizada.\n");
        PQclear(res);
        return;
    }
    printf("%-16s %-24s %s\n", "Nº SOLICITAÇÃO", "USUÁRIO", "SITUAÇÃO");
    printf("------------------------------------------------------------\n");
    for (int i = 0; i < PQntuples(res); i++) {
        long numero = atol(PQgetvalue(res, i, 0));
        printf("%03ld             %-24s %s\n", numero,
               PQgetvalue(res, i, 1), PQgetvalue(res, i, 2));
    }
    PQclear(res);
}

/* Lista os perfis existentes (so os nomes), para ajudar no cadastro. */
static void mostrar_nomes_perfis(void) {
    PGresult *res = PQexec(conn, "SELECT nome FROM perfil ORDER BY nome");
    printf("Perfis disponíveis:");
    if (PQresultStatus(res) == PGRES_TUPLES_OK)
        for (int i = 0; i < PQntuples(res); i++) printf(" %s", PQgetvalue(res, i, 0));
    printf("\n\n");
    PQclear(res);
}

/* Cadastro: nome, setor, login e perfil aceitam SOMENTE letras. */
static void cadastrar_usuario(void) {
    char cpf[20], cpf_formatado[20], setor[50], perfil_nome[50];
    char login_novo[50], senha[100], confirmacao[100], nome[100];
    long numero_solicitacao;
    char numero[32];
    PGresult *res;

    printf("\n1. CPF.\n");
    ler_string("   CPF (11 digitos): ", cpf, sizeof(cpf));
    aparar(cpf);
    if (!cpf_valido(cpf)) {
        printf("CPF invalido. Confira os digitos verificadores.\n");
        return;
    }
    formatar_cpf(cpf, cpf_formatado, sizeof(cpf_formatado));
    printf("CPF formatado: %s\n", cpf_formatado);

    const char *cpf_params[1] = {cpf};
    res = PQexecParams(conn, "SELECT 1 FROM funcionario WHERE cpf=$1", 1, NULL,
                       cpf_params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Nao foi possivel verificar o CPF: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        return;
    }
    if (PQntuples(res) > 0) {
        printf("CPF ja cadastrado.\n");
        PQclear(res);
        return;
    }
    PQclear(res);

    printf("2. Setor.\n");
    printf("   Opcao disponivel: SETOR SEGURANCA.\n");
    ler_string("   Setor: ", setor, sizeof(setor));
    aparar(setor);
    maiusculas(setor);
    if (strcmp(setor, "ADM") == 0) {
        printf("O setor ADM nao esta disponivel. Use SETOR SEGURANCA.\n");
        return;
    }
    if (strcmp(setor, "SEGURANCA") == 0 || strcmp(setor, "SETOR SEGURANCA") == 0)
        strcpy(setor, "SETOR SEGURANÇA");
    if (!so_letras(setor, 1)) {
        printf("Setor invalido: informe somente letras.\n");
        return;
    }

    printf("3. Perfil de acesso.\n");
    mostrar_nomes_perfis();
    ler_string("   Perfil de acesso: ", perfil_nome, sizeof(perfil_nome));
    aparar(perfil_nome);
    maiusculas(perfil_nome);
    if (!so_letras(perfil_nome, 0)) {
        printf("Perfil invalido.\n");
        return;
    }
    const char *perfil_params[1] = {perfil_nome};
    res = PQexecParams(conn, "SELECT 1 FROM perfil WHERE nome=$1", 1, NULL,
                       perfil_params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK || PQntuples(res) == 0) {
        printf("Perfil inexistente. Escolha um dos perfis listados.\n");
        PQclear(res);
        return;
    }
    PQclear(res);

    printf("4. Nome de usuario (login).\n");
    ler_string("   Login: ", login_novo, sizeof(login_novo));
    aparar(login_novo);
    if (!so_letras(login_novo, 0) || strlen(login_novo) < 3) {
        printf("Login invalido: use somente letras e pelo menos 3 caracteres.\n");
        return;
    }
    const char *login_params[1] = {login_novo};
    res = PQexecParams(conn, "SELECT 1 FROM usuario WHERE login=$1", 1, NULL,
                       login_params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Nao foi possivel verificar o login: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        return;
    }
    if (PQntuples(res) > 0) {
        printf("Login ja cadastrado.\n");
        PQclear(res);
        return;
    }
    PQclear(res);

    printf("5. Senha.\n");
    ler_senha("   Senha (minimo 4 caracteres): ", senha, sizeof(senha));
    printf("6. Repetir senha para confirmacao.\n");
    ler_senha("   Confirmacao da senha: ", confirmacao, sizeof(confirmacao));
    if (strlen(senha) < 4 || senha[0] == '\0') {
        printf("A senha precisa ter pelo menos 4 caracteres.\n");
        return;
    }
    if (strcmp(senha, confirmacao) != 0) {
        printf("As senhas digitadas nao sao iguais.\n");
        return;
    }

    /* A tabela funcionario exige nome; ele e solicitado depois do fluxo pedido. */
    ler_string("Nome completo (somente letras): ", nome, sizeof(nome));
    aparar(nome);
    if (!so_letras(nome, 1)) {
        printf("Nome invalido: informe o nome completo.\n");
        return;
    }

    const char *sol_params[4] = {cpf, setor, perfil_nome, login_novo};
    res = PQexecParams(conn,
        "INSERT INTO cadastro_solicitacao(cpf,setor,perfil,login) VALUES($1,$2,$3,$4) "
        "RETURNING numero_solicitacao", 4, NULL, sol_params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK || PQntuples(res) == 0) {
        printf("Nao foi possivel gerar o numero da solicitacao: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        return;
    }
    numero_solicitacao = atol(PQgetvalue(res, 0, 0));
    PQclear(res);
    snprintf(numero, sizeof(numero), "%ld", numero_solicitacao);

    PQclear(PQexec(conn, "BEGIN"));
    const char *params[6] = {nome, cpf, setor, login_novo, senha, perfil_nome};
    const char *sql =
        "WITH f AS (INSERT INTO funcionario(nome,cpf,setor,data_admissao) "
        "VALUES($1,$2,$3,CURRENT_DATE) RETURNING id_funcionario), "
        "u AS (INSERT INTO usuario(id_funcionario,login,senha_hash) "
        "SELECT id_funcionario,$4,crypt($5,gen_salt('bf')) FROM f RETURNING id_usuario) "
        "INSERT INTO usuario_perfil(id_usuario,id_perfil) "
        "SELECT u.id_usuario,p.id_perfil FROM u JOIN perfil p ON p.nome=$6";
    res = PQexecParams(conn, sql, 6, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_COMMAND_OK) {
        const char *estado = PQresultErrorField(res, PG_DIAG_SQLSTATE);
        int conflito = estado != NULL && strcmp(estado, "23505") == 0;
        printf("Erro ao cadastrar: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        PQclear(PQexec(conn, "ROLLBACK"));
        PQexecParams(conn,
            "UPDATE cadastro_solicitacao SET status='ERRO' WHERE numero_solicitacao=$1::bigint",
            1, NULL, (const char *[1]){numero}, NULL, NULL, 0);
        if (conflito)
            printf("CPF ou login ja existem.\n");
        return;
    }
    PQclear(res);

    const char *atualiza[2] = {login_novo, numero};
    res = PQexecParams(conn,
        "UPDATE cadastro_solicitacao SET status='CONCLUIDO', baixada=TRUE, "
        "id_usuario=(SELECT id_usuario FROM usuario WHERE login=$1), "
        "concluido_em=CURRENT_TIMESTAMP WHERE numero_solicitacao=$2::bigint",
        2, NULL, atualiza, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_COMMAND_OK) {
        printf("Erro ao registrar a conclusao da solicitacao: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        PQclear(PQexec(conn, "ROLLBACK"));
        return;
    }
    PQclear(res);
    PQclear(PQexec(conn, "COMMIT"));

    char descricao[240];
    snprintf(descricao, sizeof(descricao),
             "Novo usuario cadastrado: %s (perfil %s; solicitacao %ld)",
             login_novo, perfil_nome, numero_solicitacao);
    registrar_log_cadastro(numero_solicitacao, descricao);
    printf("Usuario cadastrado com sucesso.\n");
    printf("7. Numero da solicitacao para auditoria: %ld.\n", numero_solicitacao);
}

static void cadastrar_usuario_legacy(void) {
    char nome[100], cpf[20], setor[50], login_novo[50], senha[100], confirmacao[100], perfil_nome[50];

    mostrar_nomes_perfis();
    ler_string("Nome (somente letras): ", nome, sizeof(nome));
    aparar(nome);
    if (!so_letras(nome, 1)) { printf("Nome inválido: use apenas letras (sem números ou símbolos).\n"); return; }

    ler_string("CPF (11 dígitos, só números): ", cpf, sizeof(cpf));
    if (!cpf_valido(cpf)) { printf("CPF inválido. Digite exatamente 11 números.\n"); return; }

    ler_string("Setor (somente letras): ", setor, sizeof(setor));
    aparar(setor);
    if (!so_letras(setor, 1)) { printf("Setor inválido: use apenas letras (sem números ou símbolos).\n"); return; }

    ler_string("Login (somente letras, mínimo 3): ", login_novo, sizeof(login_novo));
    if (!so_letras(login_novo, 0) || strlen(login_novo) < 3) {
        printf("Login inválido: use apenas letras, sem espaços, com pelo menos 3.\n");
        return;
    }

    ler_senha("Senha (mínimo 4 caracteres): ", senha, sizeof(senha));
    ler_senha("Repita a senha: ", confirmacao, sizeof(confirmacao));
    if (strlen(senha) < 4) { printf("A senha precisa ter pelo menos 4 caracteres.\n"); return; }
    if (strcmp(senha, confirmacao) != 0) { printf("As senhas digitadas não são iguais.\n"); return; }

    ler_string("Perfil (somente letras): ", perfil_nome, sizeof(perfil_nome));
    aparar(perfil_nome);
    maiusculas(perfil_nome);
    if (!so_letras(perfil_nome, 0)) { printf("Perfil inválido: use apenas letras.\n"); return; }

    const char *params_perfil[1] = {perfil_nome};
    PGresult *resp = PQexecParams(conn, "SELECT 1 FROM perfil WHERE nome = $1",
                                  1, NULL, params_perfil, NULL, NULL, 0);
    int perfil_existe = PQresultStatus(resp) == PGRES_TUPLES_OK && PQntuples(resp) > 0;
    PQclear(resp);
    if (!perfil_existe) { printf("Perfil inexistente. Use um dos perfis listados no topo.\n"); return; }

    const char *params[6] = {nome, cpf, setor, login_novo, senha, perfil_nome};
    const char *sql =
        "WITH f AS ("
        " INSERT INTO funcionario(nome,cpf,setor,data_admissao) "
        " VALUES($1,$2,$3,CURRENT_DATE) RETURNING id_funcionario"
        "), u AS ("
        " INSERT INTO usuario(id_funcionario,login,senha_hash) "
        " SELECT id_funcionario,$4,crypt($5,gen_salt('bf')) FROM f RETURNING id_usuario"
        ") "
        "INSERT INTO usuario_perfil(id_usuario,id_perfil) "
        "SELECT u.id_usuario,p.id_perfil FROM u JOIN perfil p ON p.nome=$6";
    PGresult *res = PQexecParams(conn, sql, 6, NULL, params, NULL, NULL, 0);

    if (PQresultStatus(res) == PGRES_COMMAND_OK) {
        printf("\nUsuário cadastrado com sucesso.\n");
        char descricao[200];
        snprintf(descricao, sizeof(descricao), "Novo usuário cadastrado: %s (perfil %s)", login_novo, perfil_nome);
        registrar_log("SEGURANCA", "CADASTRO_USUARIO", descricao);
    } else {
        const char *estado = PQresultErrorField(res, PG_DIAG_SQLSTATE);
        if (estado != NULL && strcmp(estado, "23505") == 0)
            printf("\nNão foi possível cadastrar: CPF ou login já existem.\n");
        else
            printf("\nErro ao cadastrar: %s\n", PQerrorMessage(conn));
    }
    PQclear(res);
}

static void mudar_status_usuario(int id, const char *status, const char *tipo_log, const char *texto_ok) {
    char id_str[16];
    snprintf(id_str, sizeof(id_str), "%d", id);
    const char *params[2] = {id_str, status};
    PGresult *res = PQexecParams(conn,
        "UPDATE usuario SET status=$2 WHERE id_usuario=$1::integer",
        2, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("%s\n", texto_ok);
        char descricao[120];
        snprintf(descricao, sizeof(descricao), "%s (usuário ID %d)", texto_ok, id);
        registrar_log("SEGURANCA", tipo_log, descricao);
    } else if (PQresultStatus(res) == PGRES_COMMAND_OK) {
        printf("Usuário não encontrado. Confira o ID.\n");
    } else {
        printf("Erro: %s\n", PQerrorMessage(conn));
    }
    PQclear(res);
}

static void bloquear_usuario(void) {
    char login[100];
    ler_string("Login do usuário para bloquear: ", login, sizeof(login));
    aparar(login);
    if (login[0] == '\0') { printf("O login é obrigatório.\n"); return; }

    const char *params[1] = {login};
    PGresult *res = PQexecParams(conn,
        "SELECT u.id_usuario, u.status FROM usuario u WHERE u.login=$1",
        1, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Erro ao consultar usuário: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        return;
    }
    if (PQntuples(res) == 0) {
        printf("Usuário não encontrado para o login informado.\n");
        PQclear(res);
        return;
    }
    int id = atoi(PQgetvalue(res, 0, 0));
    const char *status = PQgetvalue(res, 0, 1);
    if (id == usuario_logado) {
        printf("Você não pode bloquear o seu próprio acesso.\n");
        PQclear(res);
        return;
    }
    if (strcmp(status, "BLOQUEADO") == 0) {
        printf("O usuário já está bloqueado.\n");
        PQclear(res);
        return;
    }
    if (strcmp(status, "REVOGADO") == 0) {
        printf("O usuário está revogado e não pode ser bloqueado novamente.\n");
        PQclear(res);
        return;
    }
    PQclear(res);

    res = PQexecParams(conn, "UPDATE usuario SET status='BLOQUEADO' WHERE login=$1",
                       1, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("Usuário '%s' bloqueado com sucesso.\n", login);
        char descricao[160];
        snprintf(descricao, sizeof(descricao), "Administrador bloqueou o usuário %s", login);
        registrar_log("SEGURANCA", "BLOQUEIO", descricao);
    } else {
        printf("Não foi possível bloquear o usuário '%s'.\n", login);
    }
    PQclear(res);
}

static void reativar_usuario(void) {
    char login[100];
    ler_string("Login do usuário para reativar: ", login, sizeof(login));
    aparar(login);
    if (login[0] == '\0') { printf("O login é obrigatório.\n"); return; }

    const char *params[1] = {login};
    PGresult *res = PQexecParams(conn,
        "SELECT u.status, f.status FROM usuario u "
        "JOIN funcionario f ON f.id_funcionario=u.id_funcionario WHERE u.login=$1",
        1, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Erro ao consultar usuário: %s\n", PQresultErrorMessage(res));
        PQclear(res);
        return;
    }
    if (PQntuples(res) == 0) {
        printf("Usuário não encontrado para o login informado.\n");
        PQclear(res);
        return;
    }
    const char *status_usuario = PQgetvalue(res, 0, 0);
    const char *status_funcionario = PQgetvalue(res, 0, 1);
    if (strcmp(status_usuario, "ATIVO") == 0) {
        printf("O usuário '%s' já está ativo; não precisa ser reativado.\n", login);
        PQclear(res);
        return;
    }
    if (strcmp(status_funcionario, "ATIVO") != 0) {
        printf("O funcionário vinculado está desligado; o usuário não pode ser reativado.\n");
        PQclear(res);
        return;
    }
    if (strcmp(status_usuario, "BLOQUEADO") != 0) {
        printf("O usuário está com status %s e não pode ser reativado por esta opção.\n", status_usuario);
        PQclear(res);
        return;
    }
    PQclear(res);

    res = PQexecParams(conn, "UPDATE usuario SET status='ATIVO', tentativas_incorretas=0 WHERE login=$1",
                       1, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("Usuário '%s' reativado com sucesso.\n", login);
        char descricao[160];
        snprintf(descricao, sizeof(descricao), "Administrador reativou o usuário %s", login);
        registrar_log("SEGURANCA", "DESBLOQUEIO", descricao);
    } else {
        printf("Não foi possível reativar o usuário '%s'.\n", login);
    }
    PQclear(res);
}

/* =====================================================================
 *  MANTER PERFIL DE ACESSO
 * ===================================================================== */
static void listar_perfis(void) {
    PGresult *res = PQexec(conn,
        "SELECT p.nome, COALESCE(p.descricao,''), "
        "(SELECT count(*) FROM perfil_permissao pp WHERE pp.id_perfil=p.id_perfil), "
        "(SELECT count(*) FROM usuario_perfil up WHERE up.id_perfil=p.id_perfil) "
        "FROM perfil p ORDER BY p.nome");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "%s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    printf("%-14s %-40s %-12s %s\n", "PERFIL", "DESCRIÇÃO", "PERMISSÕES", "USUÁRIOS");
    printf("-----------------------------------------------------------------------------\n");
    for (int i = 0; i < PQntuples(res); i++)
        printf("%-14s %-40.40s %-12s %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
               PQgetvalue(res, i, 2), PQgetvalue(res, i, 3));
    PQclear(res);
}

/* Cada modulo do sistema corresponde a um perfil de acesso. */
static const struct { const char *modulo; const char *perfil; } MODULO_PERFIL[] = {
    {"Administrativo", "ADMIN"},   {"Gestão", "GERENCIA"}, {"RH", "RH"},
    {"Estoque", "ESTOQUE"},        {"Vendas", "VENDAS"},   {"Compras", "COMPRAS"},
    {"Financeiro", "FINANCEIRO"},
};
#define TOTAL_MODULO_PERFIL (sizeof(MODULO_PERFIL) / sizeof(MODULO_PERFIL[0]))

static void associar_usuario_modulo(void) {
    int id = -1, op = -1;
    char id_str[16];

    listar_usuarios();
    if (!ler_inteiro("\nID do usuário: ", &id) || !usuario_existe(id)) { printf("Usuário não encontrado.\n"); return; }

    printf("\nMódulos:\n");
    for (size_t i = 0; i < TOTAL_MODULO_PERFIL; i++)
        printf("  %zu - %s\n", i + 1, MODULO_PERFIL[i].modulo);
    if (!ler_inteiro("Associar ao módulo número: ", &op) || op < 1 || op > (int)TOTAL_MODULO_PERFIL) {
        printf("Módulo inválido.\n");
        return;
    }
    const char *perfil = MODULO_PERFIL[op - 1].perfil;

    snprintf(id_str, sizeof(id_str), "%d", id);
    const char *params[2] = {id_str, perfil};
    PGresult *res = PQexecParams(conn,
        "INSERT INTO usuario_perfil(id_usuario,id_perfil) "
        "SELECT $1::integer, p.id_perfil FROM perfil p WHERE p.nome=$2 "
        "AND NOT EXISTS (SELECT 1 FROM usuario_perfil x WHERE x.id_usuario=$1::integer AND x.id_perfil=p.id_perfil)",
        2, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("Usuário associado ao módulo %s (perfil %s).\n", MODULO_PERFIL[op - 1].modulo, perfil);
        char descricao[160];
        snprintf(descricao, sizeof(descricao), "Usuário ID %d associado ao módulo %s", id, MODULO_PERFIL[op - 1].modulo);
        registrar_log("SEGURANCA", "ASSOCIACAO_MODULO", descricao);
    } else if (PQresultStatus(res) == PGRES_COMMAND_OK) {
        printf("Esse usuário já está associado a esse módulo (ou o perfil %s não existe).\n", perfil);
    } else {
        printf("Erro: %s\n", PQerrorMessage(conn));
    }
    PQclear(res);
}

/* =====================================================================
 *  PERMISSOES DE ACESSO
 * ===================================================================== */
static void listar_permissoes(void) {
    PGresult *res = PQexec(conn,
        "SELECT p.nome, pe.nome FROM perfil p "
        "JOIN perfil_permissao pp ON pp.id_perfil=p.id_perfil "
        "JOIN permissao pe ON pe.id_permissao=pp.id_permissao ORDER BY p.nome, pe.nome");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "%s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    printf("PERMISSÕES POR PERFIL\n%-14s | %s\n", "PERFIL", "PERMISSÃO");
    printf("-----------------------------------------------\n");
    for (int i = 0; i < PQntuples(res); i++)
        printf("%-14s | %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1));
    PQclear(res);

    res = PQexec(conn,
        "SELECT u.login, pe.nome FROM usuario_permissao x "
        "JOIN usuario u ON u.id_usuario=x.id_usuario "
        "JOIN permissao pe ON pe.id_permissao=x.id_permissao ORDER BY u.login, pe.nome");
    printf("\nPERMISSÕES CONCEDIDAS INDIVIDUALMENTE\n%-14s | %s\n", "USUÁRIO", "PERMISSÃO");
    printf("-----------------------------------------------\n");
    if (PQresultStatus(res) == PGRES_TUPLES_OK) {
        for (int i = 0; i < PQntuples(res); i++)
            printf("%-14s | %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1));
        if (PQntuples(res) == 0) printf("(nenhuma)\n");
    }
    PQclear(res);
}

static void mostrar_nomes_permissoes(void) {
    PGresult *res = PQexec(conn, "SELECT nome FROM permissao ORDER BY nome");
    printf("Permissões existentes:\n");
    if (PQresultStatus(res) == PGRES_TUPLES_OK)
        for (int i = 0; i < PQntuples(res); i++) printf("  %s\n", PQgetvalue(res, i, 0));
    PQclear(res);
}

static void conceder_acesso(void) {
    int id = -1;
    char id_str[16], logado_str[16], permissao[80];

    listar_usuarios();
    if (!ler_inteiro("\nID do usuário que vai receber o acesso: ", &id) || !usuario_existe(id)) {
        printf("Usuário não encontrado.\n");
        return;
    }
    printf("\n");
    mostrar_nomes_permissoes();
    ler_string("\nNome da permissão a conceder: ", permissao, sizeof(permissao));
    aparar(permissao);
    maiusculas(permissao);

    snprintf(id_str, sizeof(id_str), "%d", id);
    snprintf(logado_str, sizeof(logado_str), "%d", usuario_logado);
    const char *params[3] = {id_str, permissao, logado_str};
    PGresult *res = PQexecParams(conn,
        "INSERT INTO usuario_permissao(id_usuario,id_permissao,concedido_por) "
        "SELECT $1::integer, p.id_permissao, $3::integer FROM permissao p WHERE p.nome=$2 "
        "ON CONFLICT DO NOTHING",
        3, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        printf("Acesso concedido: %s.\n", permissao);
        char descricao[200];
        snprintf(descricao, sizeof(descricao), "Permissão %s concedida ao usuário ID %d", permissao, id);
        registrar_log("SEGURANCA", "ACESSO_CONCEDIDO", descricao);
    } else if (PQresultStatus(res) == PGRES_COMMAND_OK) {
        printf("Nada feito: a permissão não existe ou o usuário já a possui individualmente.\n");
    } else {
        printf("Erro: %s\n", PQerrorMessage(conn));
    }
    PQclear(res);
}

static void revogar_acesso(void) {
    int id = -1, op = -1;
    char id_str[16], permissao[80];

    listar_usuarios();
    if (!ler_inteiro("\nID do usuário: ", &id) || !usuario_existe(id)) { printf("Usuário não encontrado.\n"); return; }
    if (id == usuario_logado) { printf("Você não pode revogar o seu próprio acesso.\n"); return; }

    printf("\n1 - Revogar uma permissão concedida individualmente\n");
    printf("2 - Revogar TODO o acesso (a conta fica REVOGADA e não entra mais)\n");
    printf("0 - Cancelar\n");
    if (!ler_inteiro("Opção: ", &op)) { printf("Opção inválida.\n"); return; }

    snprintf(id_str, sizeof(id_str), "%d", id);
    if (op == 2) {
        mudar_status_usuario(id, "REVOGADO", "REVOGACAO", "Acesso total revogado");
    } else if (op == 1) {
        const char *pl[1] = {id_str};
        PGresult *lista = PQexecParams(conn,
            "SELECT pe.nome FROM usuario_permissao x JOIN permissao pe ON pe.id_permissao=x.id_permissao "
            "WHERE x.id_usuario=$1::integer ORDER BY pe.nome",
            1, NULL, pl, NULL, NULL, 0);
        printf("\nPermissões individuais desse usuário:\n");
        if (PQresultStatus(lista) == PGRES_TUPLES_OK) {
            for (int i = 0; i < PQntuples(lista); i++) printf("  %s\n", PQgetvalue(lista, i, 0));
            if (PQntuples(lista) == 0) printf("  (nenhuma)\n");
        }
        PQclear(lista);

        ler_string("\nNome da permissão a revogar: ", permissao, sizeof(permissao));
        aparar(permissao);
        maiusculas(permissao);
        const char *params[2] = {id_str, permissao};
        PGresult *res = PQexecParams(conn,
            "DELETE FROM usuario_permissao WHERE id_usuario=$1::integer "
            "AND id_permissao=(SELECT id_permissao FROM permissao WHERE nome=$2)",
            2, NULL, params, NULL, NULL, 0);
        if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
            printf("Permissão revogada: %s.\n", permissao);
            char descricao[200];
            snprintf(descricao, sizeof(descricao), "Permissão %s revogada do usuário ID %d", permissao, id);
            registrar_log("SEGURANCA", "ACESSO_REVOGADO", descricao);
            printf("Obs.: se o perfil do usuário também dá essa permissão, ela continua valendo.\n");
        } else if (PQresultStatus(res) == PGRES_COMMAND_OK) {
            printf("Esse usuário não tem essa permissão concedida individualmente.\n");
        } else {
            printf("Erro: %s\n", PQerrorMessage(conn));
        }
        PQclear(res);
    } else if (op != 0) {
        printf("Opção inválida.\n");
    }
}

/* =====================================================================
 *  MANTER SENHA (resetar a de outro usuario) E CONSULTAR LOGS
 * ===================================================================== */
static void resetar_senha_usuario(void) {
    char alvo[100], nova[100], confirmacao[100];
    listar_usuarios();
    ler_string("\nLogin do usuário: ", alvo, sizeof(alvo));
    ler_senha("Nova senha (mínimo 4 caracteres): ", nova, sizeof(nova));
    ler_senha("Repita a nova senha: ", confirmacao, sizeof(confirmacao));
    if (strlen(nova) < 4 || strcmp(nova, confirmacao) != 0) {
        printf("Senha inválida ou as senhas não são iguais.\n");
        return;
    }
    const char *params[2] = {nova, alvo};
    PGresult *res = PQexecParams(conn,
        "UPDATE usuario SET senha_hash=crypt($1, gen_salt('bf')), tentativas_incorretas=0 "
        "WHERE login=$2 AND status='ATIVO'",
        2, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) == PGRES_COMMAND_OK && atoi(PQcmdTuples(res)) > 0) {
        char descricao[180];
        snprintf(descricao, sizeof(descricao), "Administrador redefiniu a senha do login %s", alvo);
        registrar_log("SEGURANCA", "SENHA_REDEFINIDA", descricao);
        printf("Senha redefinida. Avise o usuário por um canal combinado.\n");
    } else {
        printf("Usuário ativo não encontrado ou erro ao redefinir a senha.\n");
    }
    PQclear(res);
}

/* Periodo obrigatorio; login e setor sao opcionais (Enter = todos). */
static void filtrar_logs(void) {
    char inicio[16], fim[16], usuario[100], setor[51], ini_iso[16], fim_iso[16];

    ler_string("Data inicial (DD/MM/AAAA): ", inicio, sizeof(inicio));
    ler_string("Data final (DD/MM/AAAA): ", fim, sizeof(fim));
    ler_string("Login (Enter para todos): ", usuario, sizeof(usuario));
    ler_string("Setor (Enter para todos, ex.: SEGURANCA, RH): ", setor, sizeof(setor));
    aparar(usuario);
    aparar(setor);
    maiusculas(setor);

    if (!data_br_para_iso(inicio, ini_iso, sizeof(ini_iso)) || !data_br_para_iso(fim, fim_iso, sizeof(fim_iso)) ||
        strcmp(ini_iso, fim_iso) > 0) {
        printf("Informe datas válidas no formato DD/MM/AAAA e em ordem.\n");
        return;
    }
#ifdef USE_MONGO
    consultar_logs_mongo(inicio, fim, usuario, setor);
#else
    const char *params[4] = {ini_iso, fim_iso, usuario, setor};
    PGresult *res = PQexecParams(conn,
        "SELECT to_char(data_hora,'YYYY-MM-DD HH24:MI:SS'), COALESCE(actor_login,'-'), "
        "COALESCE(setor,'-'), COALESCE(tipo,'-'), COALESCE(descricao,'') "
        "FROM log_acesso WHERE data_hora >= $1::date AND data_hora < ($2::date + 1) "
        "AND ($3 = '' OR actor_login = $3) AND ($4 = '' OR setor = $4) "
        "ORDER BY data_hora DESC LIMIT 500",
        4, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Falha ao consultar logs: %s\n", PQerrorMessage(conn));
    } else {
        printf("\n%-20s %-16s %-14s %-18s %s\n", "DATA/HORA", "LOGIN", "SETOR", "TIPO", "DESCRIÇÃO");
        printf("------------------------------------------------------------------------------------------\n");
        for (int i = 0; i < PQntuples(res); i++)
            printf("%-20s %-16s %-14s %-18s %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
                   PQgetvalue(res, i, 2), PQgetvalue(res, i, 3), PQgetvalue(res, i, 4));
        if (PQntuples(res) == 0) printf("Nenhum log encontrado no período informado.\n");
    }
    PQclear(res);
#endif
}

/* =====================================================================
 *  HOME - MODULO ADMINISTRATIVO E SUAS TELAS
 * ===================================================================== */
static void tela_manter_usuario(void);
static void tela_perfil_acesso(void);
static void tela_permissoes(void);
static void tela_senha(void);
static void tela_logs(void);

static void home_admin(void) {
    int op = -1;
    do {
        tela("HOME - MÓDULO ADMINISTRATIVO");
        printf("1. Manter Usuário\n");
        printf("2. Manter Perfil de Acesso\n");
        printf("3. Permissões de Acesso\n");
        printf("4. Senha ou situação da conta\n");
        printf("5. Consultar Logs\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        switch (op) {
            case 1: tela_manter_usuario(); break;
            case 2: tela_perfil_acesso(); break;
            case 3: tela_permissoes(); break;
            case 4: tela_senha(); break;
            case 5: tela_logs(); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}

static void tela_manter_usuario(void) {
    int op = -1;
    do {
        tela("MANTER USUÁRIO");
        printf("1. Listar Usuários\n");
        printf("2. Cadastrar Usuário\n");
        printf("3. Consultar Usuário\n");
        printf("4. Consultar solicitações de cadastro\n");
        printf("5. Bloquear Usuário\n");
        printf("6. Reativar Usuário\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op >= 1 && op <= 6 && !exige("USUARIOS_GERENCIAR", "gerenciar usuários")) continue;
        switch (op) {
            case 1: executar(F_LISTAR_USUARIOS, "LISTAR USUÁRIOS", listar_usuarios); break;
            case 2: executar(F_CADASTRAR_USUARIO, "CADASTRAR USUÁRIO", cadastrar_usuario); break;
            case 3: executar(F_CONSULTAR_USUARIO, "CONSULTAR USUÁRIO", consultar_usuario); break;
            case 4: executar(F_CONSULTAR_SOLICITACOES, "CONSULTAR SOLICITAÇÕES DE CADASTRO", consultar_solicitacoes_cadastro); break;
            case 5: executar(F_BLOQUEAR_USUARIO, "BLOQUEAR USUÁRIO", bloquear_usuario); break;
            case 6: executar(F_REATIVAR_USUARIO, "REATIVAR USUÁRIO", reativar_usuario); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}

static void tela_perfil_acesso(void) {
    int op = -1;
    do {
        tela("MANTER PERFIL DE ACESSO");
        printf("1. Listar Perfis de Acesso\n");
        printf("2. Associar Usuário a Módulo\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op >= 1 && op <= 2 && !exige("PERMISSOES_GERENCIAR", "gerenciar perfis de acesso")) continue;
        switch (op) {
            case 1: executar(F_LISTAR_PERFIS, "LISTAR PERFIS DE ACESSO", listar_perfis); break;
            case 2: executar(F_ASSOCIAR_MODULO, "ASSOCIAR USUÁRIO A MÓDULO", associar_usuario_modulo); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}

static void tela_permissoes(void) {
    int op = -1;
    do {
        tela("PERMISSÕES DE ACESSO");
        printf("1. Listar Permissões\n");
        printf("2. Conceder acesso ao Usuário\n");
        printf("3. Revogar acesso de Usuário\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op >= 1 && op <= 3 && !exige("PERMISSOES_GERENCIAR", "gerenciar permissões")) continue;
        switch (op) {
            case 1: executar(F_LISTAR_PERMISSOES, "LISTAR PERMISSÕES", listar_permissoes); break;
            case 2: executar(F_CONCEDER_ACESSO, "CONCEDER ACESSO AO USUÁRIO", conceder_acesso); break;
            case 3: executar(F_REVOGAR_ACESSO, "REVOGAR ACESSO DE USUÁRIO", revogar_acesso); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}

static void tela_senha(void) {
    int op = -1;
    do {
        tela("SENHA OU SITUAÇÃO DA CONTA");
        printf("1. Alterar Senha (de si mesmo)\n");
        printf("2. Resetar senha do Usuário\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op == 2 && !exige("USUARIOS_GERENCIAR", "resetar senha de outro usuário")) continue;
        switch (op) {
            case 1: executar(F_ALTERAR_SENHA, "ALTERAR MINHA SENHA", alterar_senha); break;
            case 2: executar(F_RESETAR_SENHA, "RESETAR SENHA DE USUÁRIO", resetar_senha_usuario); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}

static void tela_logs(void) {
    int op = -1;
    do {
        tela("CONSULTAR LOGS");
        printf("1. Filtrar Logs\n\n");
        printf("0. Voltar\n\n");
        if (!ler_inteiro("Opção: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op == 1 && !exige("LOGS_VISUALIZAR", "consultar logs")) continue;
        switch (op) {
            case 1: executar(F_FILTRAR_LOGS, "FILTRAR LOGS", filtrar_logs); break;
            case 0: break;
            default: aviso("Opção inválida.");
        }
    } while (op != 0);
}


/* =====================================================================
 *  OUTROS MODULOS (Estoque, Vendas, Compras, Gestao, Financeiro, RH)
 * ===================================================================== */
static void listar_produtos(void) {
    PGresult *res = PQexec(conn,
        "SELECT id_produto,codigo,nome,quantidade,estoque_minimo FROM estoque_produto WHERE ativo ORDER BY nome");
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        printf("Falha ao consultar produtos: %s\n", PQerrorMessage(conn));
    } else {
        printf("\nID  CODIGO              PRODUTO                                  SALDO       MINIMO\n");
        for (int i = 0; i < PQntuples(res); i++)
            printf("%-3s %-20s %-40s %-11s %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
                   PQgetvalue(res, i, 2), PQgetvalue(res, i, 3), PQgetvalue(res, i, 4));
        if (PQntuples(res) == 0) printf("Nenhum produto cadastrado.\n");
    }
    PQclear(res);
}

static void atualizar_alerta_estoque(const char *id_produto) {
    const char *params[1] = {id_produto};
    executar_atualizacao(
        "INSERT INTO compras_alerta_reposicao(id_produto,quantidade_atual,estoque_minimo) "
        "SELECT id_produto,quantidade,estoque_minimo FROM estoque_produto "
        "WHERE id_produto=$1::bigint AND ativo AND quantidade <= estoque_minimo "
        "ON CONFLICT (id_produto) WHERE status='ABERTO' "
        "DO UPDATE SET quantidade_atual=EXCLUDED.quantidade_atual,estoque_minimo=EXCLUDED.estoque_minimo",
        1, params);
}

static void modulo_estoque(void) {
    static const char *const permissoes[] = {"ESTOQUE_VISUALIZAR", "ESTOQUE_PRODUTOS_GERENCIAR", "ESTOQUE_MINIMO_GERENCIAR"};
    if (!tem_alguma_permissao(permissoes, 3)) { aviso("Acesso negado ao módulo de Estoque."); return; }
    int op = -1;
    do {
        tela("ESTOQUE");
        if (tem_permissao("ESTOQUE_PRODUTOS_GERENCIAR")) printf("1 - Cadastrar produto\n3 - Registrar entrada de estoque\n");
        if (tem_permissao("ESTOQUE_VISUALIZAR")) printf("2 - Listar produtos e saldos\n");
        if (tem_permissao("ESTOQUE_MINIMO_GERENCIAR")) printf("4 - Definir estoque mínimo\n");
        printf("0 - Voltar\n");
        if (!ler_inteiro("Escolha: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op == 1) {
            char codigo[41], nome[121];
            if (!tem_permissao("ESTOQUE_PRODUTOS_GERENCIAR")) { aviso("Acesso negado."); continue; }
            ler_string("Código do produto: ", codigo, sizeof(codigo));
            ler_string("Nome: ", nome, sizeof(nome));
            if (!codigo[0] || !nome[0]) { aviso("Código e nome são obrigatórios."); continue; }
            const char *p[2] = {codigo, nome};
            if (executar_atualizacao("INSERT INTO estoque_produto(codigo,nome) VALUES($1,$2)", 2, p)) {
                registrar_log("ESTOQUE", "PRODUTO_CADASTRADO", codigo);
                puts("Produto cadastrado.");
            }
        } else if (op == 2) {
            if (!tem_permissao("ESTOQUE_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            listar_produtos();
        } else if (op == 3 || op == 4) {
            int id;
            char idtxt[24], quantidade[32];
            const char *perm = op == 3 ? "ESTOQUE_PRODUTOS_GERENCIAR" : "ESTOQUE_MINIMO_GERENCIAR";
            if (!tem_permissao(perm)) { aviso("Acesso negado."); continue; }
            if (!ler_inteiro("ID do produto: ", &id) || id <= 0) { aviso("ID inválido."); continue; }
            snprintf(idtxt, sizeof(idtxt), "%d", id);
            ler_string(op == 3 ? "Quantidade recebida: " : "Novo estoque mínimo: ", quantidade, sizeof(quantidade));
            char *fim = NULL;
            double q = strtod(quantidade, &fim);
            if (fim == quantidade || *fim || q < 0 || (op == 3 && q == 0)) { aviso("Quantidade inválida."); continue; }
            const char *p[2] = {quantidade, idtxt};
            const char *sql = op == 3
                ? "UPDATE estoque_produto SET quantidade=quantidade+$1::numeric WHERE id_produto=$2::bigint AND ativo"
                : "UPDATE estoque_produto SET estoque_minimo=$1::numeric WHERE id_produto=$2::bigint AND ativo";
            if (executar_atualizacao(sql, 2, p)) {
                atualizar_alerta_estoque(idtxt);
                registrar_log("ESTOQUE", op == 3 ? "ENTRADA_ESTOQUE" : "ESTOQUE_MINIMO_ALTERADO", idtxt);
                puts("Estoque atualizado.");
            }
        } else if (op != 0) { aviso("Opção inválida."); continue; }
        if (op != 0) pausa();
    } while (op != 0);
}

static void modulo_vendas(void) {
    static const char *const permissoes[] = {"VENDAS_VISUALIZAR", "VENDAS_CADASTRAR"};
    if (!tem_alguma_permissao(permissoes, 2)) { aviso("Acesso negado ao módulo de Vendas."); return; }
    int op = -1;
    do {
        tela("VENDAS");
        if (tem_permissao("VENDAS_CADASTRAR")) printf("1 - Nova venda\n");
        if (tem_permissao("VENDAS_VISUALIZAR")) printf("2 - Consultar vendas\n");
        printf("0 - Voltar\n");
        if (!ler_inteiro("Escolha: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op == 1) {
            int id;
            char idtxt[24], quantidade[32], valor[32];
            if (!tem_permissao("VENDAS_CADASTRAR")) { aviso("Acesso negado."); continue; }
            if (!ler_inteiro("ID do produto: ", &id) || id <= 0) { aviso("ID inválido."); continue; }
            snprintf(idtxt, sizeof(idtxt), "%d", id);
            ler_string("Quantidade: ", quantidade, sizeof(quantidade));
            ler_string("Valor unitário: ", valor, sizeof(valor));
            char *fim = NULL;
            double q = strtod(quantidade, &fim);
            if (fim == quantidade || *fim || q <= 0) { aviso("Quantidade inválida."); continue; }
            double v = strtod(valor, &fim);
            if (fim == valor || *fim || v < 0) { aviso("Valor inválido."); continue; }
            const char *p[4] = {quantidade, idtxt, valor, login_logado};
            PGresult *res = PQexecParams(conn,
                "WITH baixa AS (UPDATE estoque_produto SET quantidade=quantidade-$1::numeric "
                "WHERE id_produto=$2::bigint AND ativo AND quantidade >= $1::numeric "
                "RETURNING id_produto,quantidade,estoque_minimo) "
                "INSERT INTO vendas_venda(id_produto,quantidade,valor_unitario,vendedor) "
                "SELECT id_produto,$1::numeric,$3::numeric,$4 FROM baixa RETURNING id_produto",
                4, NULL, p, NULL, NULL, 0);
            if (PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res) > 0) {
                atualizar_alerta_estoque(idtxt);
                registrar_log("VENDAS", "VENDA_CADASTRADA", idtxt);
                puts("Venda registrada e estoque atualizado.");
            } else if (PQresultStatus(res) == PGRES_TUPLES_OK) puts("Produto inexistente ou saldo insuficiente.");
            else printf("Falha ao registrar venda: %s\n", PQerrorMessage(conn));
            PQclear(res);
        } else if (op == 2) {
            if (!tem_permissao("VENDAS_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            PGresult *res = PQexec(conn,
                "SELECT v.id_venda,v.data_hora,p.nome,v.quantidade,v.valor_unitario,v.vendedor "
                "FROM vendas_venda v JOIN estoque_produto p USING(id_produto) ORDER BY v.data_hora DESC LIMIT 100");
            if (PQresultStatus(res) == PGRES_TUPLES_OK) {
                for (int i = 0; i < PQntuples(res); i++)
                    printf("Venda %s | %s | %s | qtd %s | R$ %s | %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
                           PQgetvalue(res, i, 2), PQgetvalue(res, i, 3), PQgetvalue(res, i, 4), PQgetvalue(res, i, 5));
                if (PQntuples(res) == 0) puts("Nenhuma venda registrada.");
            } else printf("Falha ao consultar vendas: %s\n", PQerrorMessage(conn));
            PQclear(res);
        } else if (op != 0) { aviso("Opção inválida."); continue; }
        if (op != 0) pausa();
    } while (op != 0);
}

static void modulo_compras(void) {
    static const char *const permissoes[] = {"COMPRAS_ALERTAS_VISUALIZAR", "COMPRAS_VISUALIZAR", "COMPRAS_EDITAR"};
    if (!tem_alguma_permissao(permissoes, 3)) { aviso("Acesso negado ao módulo de Compras."); return; }
    int op = -1;
    do {
        tela("COMPRAS");
        if (tem_permissao("COMPRAS_ALERTAS_VISUALIZAR") || tem_permissao("COMPRAS_VISUALIZAR"))
            printf("1 - Consultar alertas de reposição\n");
        if (tem_permissao("COMPRAS_EDITAR")) printf("2 - Registrar recebimento de compra\n");
        printf("0 - Voltar\n");
        if (!ler_inteiro("Escolha: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op == 1) {
            if (!tem_permissao("COMPRAS_ALERTAS_VISUALIZAR") && !tem_permissao("COMPRAS_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            PGresult *res = PQexec(conn,
                "SELECT a.id_alerta,p.id_produto,p.nome,a.quantidade_atual,a.estoque_minimo,a.criado_em "
                "FROM compras_alerta_reposicao a JOIN estoque_produto p USING(id_produto) "
                "WHERE a.status='ABERTO' ORDER BY a.criado_em");
            if (PQresultStatus(res) == PGRES_TUPLES_OK) {
                for (int i = 0; i < PQntuples(res); i++)
                    printf("Alerta %s | produto %s (%s) | saldo %s | mínimo %s | %s\n", PQgetvalue(res, i, 0),
                           PQgetvalue(res, i, 2), PQgetvalue(res, i, 1), PQgetvalue(res, i, 3),
                           PQgetvalue(res, i, 4), PQgetvalue(res, i, 5));
                if (PQntuples(res) == 0) puts("Não há alertas abertos.");
            } else printf("Falha ao consultar alertas: %s\n", PQerrorMessage(conn));
            PQclear(res);
        } else if (op == 2) {
            int id;
            char idtxt[24], quantidade[32], custo[32];
            if (!tem_permissao("COMPRAS_EDITAR")) { aviso("Acesso negado."); continue; }
            if (!ler_inteiro("ID do produto: ", &id) || id <= 0) { aviso("ID inválido."); continue; }
            snprintf(idtxt, sizeof(idtxt), "%d", id);
            ler_string("Quantidade recebida: ", quantidade, sizeof(quantidade));
            ler_string("Custo unitário: ", custo, sizeof(custo));
            char *fim = NULL;
            double q = strtod(quantidade, &fim);
            if (fim == quantidade || *fim || q <= 0) { aviso("Quantidade inválida."); continue; }
            double c = strtod(custo, &fim);
            if (fim == custo || *fim || c < 0) { aviso("Custo inválido."); continue; }
            if (!executar_atualizacao("BEGIN", 0, NULL)) { pausa(); continue; }
            const char *p[4] = {quantidade, idtxt, custo, login_logado};
            int ok = executar_atualizacao("INSERT INTO compras_pedido(id_produto,quantidade,custo_unitario,comprador) "
                                          "VALUES($2::bigint,$1::numeric,$3::numeric,$4)", 4, p);
            const char *p2[2] = {quantidade, idtxt};
            ok = ok && executar_atualizacao("UPDATE estoque_produto SET quantidade=quantidade+$1::numeric "
                                            "WHERE id_produto=$2::bigint AND ativo", 2, p2);
            const char *p3[1] = {idtxt};
            ok = ok && executar_atualizacao("UPDATE compras_alerta_reposicao SET status='ATENDIDO',atendido_em=CURRENT_TIMESTAMP "
                                            "WHERE id_produto=$1::bigint AND status='ABERTO'", 1, p3);
            if (ok) {
                executar_atualizacao("COMMIT", 0, NULL);
                registrar_log("COMPRAS", "COMPRA_RECEBIDA", idtxt);
                puts("Compra registrada; saldo atualizado e alerta atendido.");
            } else {
                executar_atualizacao("ROLLBACK", 0, NULL);
            }
        } else if (op != 0) { aviso("Opção inválida."); continue; }
        if (op != 0) pausa();
    } while (op != 0);
}

static void relatorio_vendas(void) {
    PGresult *res = PQexec(conn,
        "SELECT count(*),COALESCE(sum(quantidade*valor_unitario),0) FROM vendas_venda "
        "WHERE data_hora >= date_trunc('month',CURRENT_DATE)");
    if (PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res))
        printf("Vendas no mês: %s | faturamento: R$ %s\n", PQgetvalue(res, 0, 0), PQgetvalue(res, 0, 1));
    else printf("Falha no relatório: %s\n", PQerrorMessage(conn));
    PQclear(res);
}

static void relatorio_estoque(void) {
    PGresult *res = PQexec(conn,
        "SELECT codigo,nome,quantidade,estoque_minimo FROM estoque_produto WHERE ativo "
        "ORDER BY (quantidade<=estoque_minimo) DESC,nome");
    if (PQresultStatus(res) == PGRES_TUPLES_OK) {
        for (int i = 0; i < PQntuples(res); i++)
            printf("%s | %s | saldo %s | mínimo %s%s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
                   PQgetvalue(res, i, 2), PQgetvalue(res, i, 3),
                   atof(PQgetvalue(res, i, 2)) <= atof(PQgetvalue(res, i, 3)) ? " | REPOSIÇÃO NECESSÁRIA" : "");
        if (PQntuples(res) == 0) puts("Nenhum produto cadastrado.");
    } else printf("Falha no relatório: %s\n", PQerrorMessage(conn));
    PQclear(res);
}

static void relatorio_compras(void) {
    PGresult *res = PQexec(conn,
        "SELECT count(*),COALESCE(sum(quantidade*custo_unitario),0) FROM compras_pedido "
        "WHERE data_hora >= date_trunc('month',CURRENT_DATE)");
    if (PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res))
        printf("Compras recebidas no mês: %s | custo total: R$ %s\n", PQgetvalue(res, 0, 0), PQgetvalue(res, 0, 1));
    else printf("Falha no relatório: %s\n", PQerrorMessage(conn));
    PQclear(res);
}

/* Lê valores monetários aceitando ponto ou vírgula como separador decimal. */
static int ler_valor_decimal(const char *mensagem, double *valor) {
    char texto[64];
    ler_string(mensagem, texto, sizeof(texto));
    aparar(texto);
    for (size_t i = 0; texto[i] != '\0'; i++)
        if (texto[i] == ',') texto[i] = '.';

    char *fim = NULL;
    *valor = strtod(texto, &fim);
    return texto[0] != '\0' && fim != texto && *fim == '\0';
}

/* Calcula o lucro unitário e a margem sobre o preço de venda. */
static void calcular_margem_lucro(void) {
    double custo, preco_venda;
    if (!ler_valor_decimal("Custo unitário (R$): ", &custo) || custo <= 0 ||
        !ler_valor_decimal("Preço de venda (R$): ", &preco_venda) || preco_venda < 0) {
        aviso("Informe valores numéricos válidos. O custo deve ser maior que zero.");
        return;
    }

    double lucro = preco_venda - custo;
    double margem = preco_venda > 0 ? (lucro / preco_venda) * 100.0 : 0.0;
    double markup = (lucro / custo) * 100.0;
    printf("\nRESULTADO DA MARGEM DE LUCRO\n");
    printf("Custo unitário:        R$ %.2f\n", custo);
    printf("Preço de venda:        R$ %.2f\n", preco_venda);
    printf("Lucro unitário:         R$ %.2f\n", lucro);
    if (preco_venda > 0)
        printf("Margem sobre a venda:   %.2f%%\n", margem);
    else
        printf("Margem sobre a venda:   não calculada (preço de venda igual a zero)\n");
    printf("Acréscimo sobre o custo: %.2f%%\n", markup);
}

/* Calcula o preço de venda necessário para atingir a margem desejada. */
static void calcular_margem_precos(void) {
    double custo, margem_desejada;
    if (!ler_valor_decimal("Custo unitário (R$): ", &custo) || custo < 0 ||
        !ler_valor_decimal("Margem desejada sobre a venda (%%): ", &margem_desejada) ||
        margem_desejada < 0 || margem_desejada >= 100) {
        aviso("Informe um custo válido e uma margem entre 0 e 99,99%.");
        return;
    }

    double preco_venda = custo / (1.0 - margem_desejada / 100.0);
    double lucro = preco_venda - custo;
    printf("\nRESULTADO DA MARGEM DE PREÇOS\n");
    printf("Custo unitário:        R$ %.2f\n", custo);
    printf("Margem desejada:       %.2f%%\n", margem_desejada);
    printf("Preço de venda sugerido: R$ %.2f\n", preco_venda);
    printf("Lucro unitário estimado: R$ %.2f\n", lucro);
}

static void modulo_relatorios(void) {
    static const char *const permissoes[] = {"RELATORIOS_VISUALIZAR", "LOGS_VISUALIZAR"};
    if (!tem_alguma_permissao(permissoes, 2)) { aviso("Acesso negado aos relatórios e logs."); return; }
    int op = -1;
    do {
        tela("GESTÃO / RELATÓRIOS");
        if (tem_permissao("RELATORIOS_VISUALIZAR"))
            printf("1 - Relatório de vendas e faturamento mensal\n"
                   "2 - Relatório de estoque e itens no mínimo\n"
                   "3 - Relatório de compras\n\n"
                   "----- ANÁLISE DE PREÇOS -----\n"
                   "4 - Calcular margem de lucro\n"
                   "5 - Calcular margem de preços\n");
        if (tem_permissao("LOGS_VISUALIZAR")) printf("6 - Consultar logs de auditoria\n");
        printf("0 - Voltar\n");
        if (!ler_inteiro("Escolha: ", &op)) { op = -1; aviso("Entrada inválida."); continue; }
        if (op >= 1 && op <= 3) {
            if (!tem_permissao("RELATORIOS_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            tela(op == 1 ? "RELATÓRIO DE VENDAS" : op == 2 ? "RELATÓRIO DE ESTOQUE" : "RELATÓRIO DE COMPRAS");
            if (op == 1) relatorio_vendas(); else if (op == 2) relatorio_estoque(); else relatorio_compras();
            pausa();
        } else if (op == 4 || op == 5) {
            if (!tem_permissao("RELATORIOS_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            tela(op == 4 ? "CALCULAR MARGEM DE LUCRO" : "CALCULAR MARGEM DE PREÇOS");
            if (op == 4) calcular_margem_lucro(); else calcular_margem_precos();
            pausa();
        } else if (op == 6) {
            if (!tem_permissao("LOGS_VISUALIZAR")) { aviso("Acesso negado."); continue; }
            tela("CONSULTAR LOGS");
            filtrar_logs();
            pausa();
        } else if (op != 0) aviso("Opção inválida.");
    } while (op != 0);
}

static void modulo_contas_receber(void) {
    if (!exige("FINANCEIRO_VISUALIZAR", "acessar Contas a Receber")) return;
    tela("CONTAS A RECEBER");
    relatorio_vendas();
    pausa();
}

static void modulo_contas_pagar(void) {
    if (!exige("FINANCEIRO_VISUALIZAR", "acessar Contas a Pagar")) return;
    tela("CONTAS A PAGAR");
    relatorio_compras();
    pausa();
}

static void modulo_rh(void) {
    if (!exige("RH_VISUALIZAR", "acessar o RH")) return;
    tela("RECURSOS HUMANOS");
    PGresult *res = PQexec(conn,
        "SELECT f.nome,f.setor,u.login,f.status,f.data_admissao FROM funcionario f "
        "LEFT JOIN usuario u USING(id_funcionario) ORDER BY f.nome");
    if (PQresultStatus(res) == PGRES_TUPLES_OK)
        for (int i = 0; i < PQntuples(res); i++)
            printf("%s | %s | login: %s | %s | admissão: %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1),
                   PQgetvalue(res, i, 2), PQgetvalue(res, i, 3), PQgetvalue(res, i, 4));
    else printf("Falha ao consultar funcionários: %s\n", PQerrorMessage(conn));
    PQclear(res);
    pausa();
}

/* =====================================================================
 *  HOME (tela principal) E MAIN
 * ===================================================================== */
static void minhas_permissoes(void) {
    const char *params[1] = {login_logado};
    PGresult *res = PQexecParams(conn,
        "SELECT p.nome, pe.nome FROM usuario u "
        "JOIN usuario_perfil up ON up.id_usuario = u.id_usuario "
        "JOIN perfil p ON p.id_perfil = up.id_perfil "
        "JOIN perfil_permissao pp ON pp.id_perfil = p.id_perfil "
        "JOIN permissao pe ON pe.id_permissao = pp.id_permissao "
        "WHERE u.login = $1 "
        "UNION ALL "
        "SELECT '(individual)', pe.nome FROM usuario u "
        "JOIN usuario_permissao x ON x.id_usuario = u.id_usuario "
        "JOIN permissao pe ON pe.id_permissao = x.id_permissao WHERE u.login = $1 "
        "ORDER BY 1, 2",
        1, NULL, params, NULL, NULL, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        fprintf(stderr, "%s\n", PQerrorMessage(conn));
        PQclear(res);
        return;
    }
    printf("%-16s | %s\n", "ORIGEM", "PERMISSÃO");
    printf("-----------------------------------------------\n");
    for (int i = 0; i < PQntuples(res); i++)
        printf("%-16s | %s\n", PQgetvalue(res, i, 0), PQgetvalue(res, i, 1));
    if (PQntuples(res) == 0) printf("(nenhuma permissão)\n");
    PQclear(res);
}

typedef struct {
    const char *nome;
    const char *perms[3];
    size_t n;
    void (*abrir)(void);
} Modulo;

static const Modulo MODULOS[] = {
    {"Módulo Administrativo",      {"USUARIOS_GERENCIAR"}, 1, home_admin},
    {"Módulo de Gestão",           {"RELATORIOS_VISUALIZAR", "LOGS_VISUALIZAR"}, 2, modulo_relatorios},
    {"Módulo de RH",               {"RH_VISUALIZAR"}, 1, modulo_rh},
    {"Módulo de Estoque",          {"ESTOQUE_VISUALIZAR", "ESTOQUE_PRODUTOS_GERENCIAR", "ESTOQUE_MINIMO_GERENCIAR"}, 3, modulo_estoque},
    {"Módulo de Vendas",           {"VENDAS_VISUALIZAR", "VENDAS_CADASTRAR"}, 2, modulo_vendas},
    {"Módulo de Compras",          {"COMPRAS_VISUALIZAR", "COMPRAS_EDITAR", "COMPRAS_ALERTAS_VISUALIZAR"}, 3, modulo_compras},
    {"Módulo de Contas a Receber", {"FINANCEIRO_VISUALIZAR"}, 1, modulo_contas_receber},
    {"Módulo de Contas a Pagar",   {"FINANCEIRO_VISUALIZAR"}, 1, modulo_contas_pagar},
};
#define TOTAL_MODULOS (sizeof(MODULOS) / sizeof(MODULOS[0]))

static void home_principal(void) {
    int op = -1;
    do {
        size_t visiveis[TOTAL_MODULOS];
        int total = 0;

        tela("HOME");
        printf("========== MODULOS DO SISTEMA ==========\n");
        for (size_t i = 0; i < TOTAL_MODULOS; i++) {
            if (tem_alguma_permissao(MODULOS[i].perms, MODULOS[i].n)) {
                visiveis[total++] = i;
                printf("%d. %s\n", total, MODULOS[i].nome);
            }
        }
        printf("%d. Minhas permissões\n", total + 1);
        printf("%d. Alterar minha senha\n", total + 2);
        printf("\n========== MINHA CONTA ==========\n");
        printf("P. Minhas permissoes\n");
        printf("A. Alterar minha senha\n");
        printf("\n----------------------------------\n");
        printf("0. Sair\n");

        char escolha[16];
        ler_string("Opção: ", escolha, sizeof(escolha));
        aparar(escolha);
        if (strcmp(escolha, "A") == 0 || strcmp(escolha, "a") == 0) {
            executar(F_ALTERAR_SENHA, "ALTERAR MINHA SENHA", alterar_senha);
            continue;
        }
        if (strcmp(escolha, "P") == 0 || strcmp(escolha, "p") == 0) {
            tela("MINHAS PERMISSÕES");
            minhas_permissoes();
            pausa();
            continue;
        }
        char *fim = NULL;
        long numero_opcao = strtol(escolha, &fim, 10);
        if (escolha[0] == '\0' || fim == escolha || *fim != '\0') {
            op = -1;
            aviso("Opção inválida.");
            continue;
        }
        op = (int)numero_opcao;
        if (op >= 1 && op <= total) {
            MODULOS[visiveis[op - 1]].abrir();
        } else if (op != 0) {
            aviso("Opção inválida.");
        }
    } while (op != 0);
}

int main(void) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    if (!conectar()) return 1;
    garantir_tabelas();
#ifdef USE_MONGO
    if (!conectar_mongodb()) {
        PQfinish(conn);
        desconectar_mongodb();
        return 1;
    }
#endif

    int sair = 0;
    while (!sair) {
        usuario_logado = 0;
        login_logado[0] = '\0';
        tela("LOGIN");

        int r = login();
        if (r < 0) {
            sair = 1;
        } else if (r == 0) {
            pausa();
        } else {
            home_principal();
            registrar_log("SEGURANCA", "LOGOFF", "Usuário encerrou a sessão");
        }
    }

    PQfinish(conn);
#ifdef USE_MONGO
    desconectar_mongodb();
#endif
    printf("Até logo!\n");
    return 0;
}
