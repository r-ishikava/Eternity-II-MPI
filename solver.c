/*
* Código adaptado de eternity.c dos materiais didáticos para programação paralela UFABC
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpi.h>

typedef struct {
    int colors[4];
    int rotation; // 0: 0º, 1: 90º, 2: 180º, 3: 270º no sentido horário
    int set; // Se a peça está sendo usada no tabuleiro
    int id;
} Tile;

// Estrura para guardar rotação específica de uma peça
typedef struct {
    Tile* tile;
    int rotation;
} RotatedTile;

typedef struct {
    int size; // Largura do tabuleiro
    Tile** tiles; // Lista de peças
    Tile*** bstate; // Posição das peças no tabuleiro
    int colors; // Número de cores possíveis
    RotatedTile**** tiles_by_color; // Peças organizadas por cor
} Board;


MPI_Datatype mpi_tile;
int solution_found = 0;

#define REQUEST 1 // Requisita tarefa
#define WORK 2 // Conteúdo da tarefa
#define SOLUTION_FOUND 3 // Solução encontrada, sair do loop de trabalho
#define OVER 4 // Terminar execução
#define SOLUTION 5 // Conteudo da solução

#define TIME 1

void master_process(int); // Processo rank 0
void worker_process(int); // Demais processos
Tile* create_tile(int[4], int);
int delegate_work(Tile**, int); // Envia tarefa a um trabalhador
int take_work(Board*, Tile*, Tile*, int); // Recebe uma tarefa do mestre
Board* create_board(); // Lê problema da entrada padrão
void free_board(Board*);
void free_worker_board(Board*);
int valid_move(Board*, Tile*, int, int);
int get_tile_color(Tile*, int);
void tile_mpialize(MPI_Datatype*); // Cria tipo MPI para ser enviado
int find_corner(Tile**, int); // Encontra a primeira peça que seja uma quina
Board* create_empty_board(int, int); // Cria estrutura de board sem stdin
void organize_colors(Board*); // Separa peças de acordo com a cor superior e da esquerda em diferentes rotações
int play(Board*, int); // Explora tabuleiro até o final
int partial_play(Board*, int, int); // Explora o tabuleiro até uma profundidade
RotatedTile* fix_tile_rotation(Tile*, int); // Guarda uma peça em uma rotação específica, função para organize_colors

int main(int argc, char* argv[]) {
    MPI_Init(&argc, &argv);

    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    tile_mpialize(&mpi_tile);

    // Versão sequencial
    if (size == 1) {
        double start = MPI_Wtime();
        Board* board = create_board();
        int result = play(board, 0);
        double end = MPI_Wtime();
        if (TIME) printf("%lf\n", end - start);
        for (int i = 0; i < board->size * board->size; i++) {
            Tile* tile = board->bstate[i / board->size][i % board->size];
            printf("%d %d\n", tile->id, tile->rotation);
        }
        free_board(board);
    } else { // Versão paralela
        if (rank == 0) {
            master_process(size - 1);
        } else {
            worker_process(rank);
        }
    }

    MPI_Finalize();

    return 0;
}

int delegate_work(Tile** partial, int depth) {
    // Peças já colocadas no tabuleiro
    Tile* partial_resolved = malloc(depth * sizeof(Tile));
    for (int i = 0; i < depth; i++) {
        partial_resolved[i] = *partial[i];
    }

    // Checa se um trabalhador está pronto ou se achou uma solução
    MPI_Status status;
    MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG, MPI_COMM_WORLD, &status);
    // Escuta por requisições de trabalho
    if (status.MPI_TAG == REQUEST) {
        MPI_Recv(NULL, 0, MPI_INT, MPI_ANY_SOURCE, REQUEST, MPI_COMM_WORLD, &status);
        int request_source = status.MPI_SOURCE;
        MPI_Send(partial_resolved, depth, mpi_tile, request_source, WORK, MPI_COMM_WORLD);
        free(partial_resolved);
        return 0;
    } else if (status.MPI_TAG == SOLUTION_FOUND) { // Caso uma solução seja encontrada abortar
        solution_found = 1;
        free(partial_resolved);
        return -1;
    }
    return 0;
}

// Cria tabuleiros parcialmente preenchidos até um número depth de peças
// Função para o processo mastre
int partial_play(Board* game, int index, int depth) {
    int flag = 0;
    MPI_Status status;
    MPI_Iprobe(MPI_ANY_SOURCE, SOLUTION_FOUND, MPI_COMM_WORLD, &flag, &status);
    if (flag) {
        solution_found = 1;
        return -1;
    }

    int tile_count = game->size * game->size;
    int x = index / game->size;
    int y = index % game->size;
    int upper_color, left_color, i = 0;
    // Coloca peças no tabuleiro
    // A validade da peça em outros casos é garantida por tiles_by_color
    // que guarda as peças que são compatível com a posição atual baseado na cor direita da peça
    // à esquerda e na cor de baixo da peça superior
    if (y > 0) left_color = get_tile_color(game->bstate[x][y-1], 1);
    else left_color = 0;
    if (x > 0) upper_color = get_tile_color(game->bstate[x-1][y], 2);
    else upper_color = 0;
    while (game->tiles_by_color[upper_color][left_color][i] != NULL) {
        RotatedTile* rtile = game->tiles_by_color[upper_color][left_color][i];
        Tile* tile = rtile->tile;
        i++;
        if (tile->set) continue;
        tile->set = 1;
        tile->rotation = rtile->rotation;
        // A função valid move é chamada apenas se a posição for na borda inferior ou direita
        if ((x < game->size - 1 && y < game->size - 1) || valid_move(game, tile, x, y)) {
            game->bstate[x][y] = tile;
            // Número de peças desejado não alcançado, tentar próxima posição
            if (index < depth - 1) {
                int result = partial_play(game, index + 1, depth);
                if (result == -1) {
                    return -1;
                }
            } else if (index == depth - 1) {
                // Profundidade desejada alcançada, enviar peças a um trabalhador
                Tile** partial_board = malloc(depth * sizeof(Tile*));
                for (int k = 0; k < depth; k++) {
                    int w = k / game->size;
                    int z = k % game->size;
                    partial_board[k] = game->bstate[w][z];
                }
                // O valor de retorno -1 indica que uma solução foi encontrada, abortar
                if (delegate_work(partial_board, depth) == -1) {
                    free(partial_board);
                    return -1;
                }
                free(partial_board);
            }
            game->bstate[x][y] = NULL;
        }
        tile->set = 0;
    }
    //no solution was found
    return 0;
}

// Mesma lógica de partial_play, porém inicia de uma posição arbitrária até o final
int play(Board *game, int index) {
    int flag = 0;
    MPI_Iprobe(0, OVER, MPI_COMM_WORLD, &flag, MPI_STATUS_IGNORE);
    // Solução encontrada por outro processo, abortar
    if (flag) return -1;

    int tile_count = game->size * game->size;
    int x = index / game->size;
    int y = index % game->size;
    int upper_color, left_color, i = 0;
    if (y > 0) left_color = get_tile_color(game->bstate[x][y-1], 1);
    else left_color = 0;
    if (x > 0) upper_color = get_tile_color(game->bstate[x-1][y], 2);
    else upper_color = 0;
    // Itera pelas peças que contêm a cor da face direita da peça à esquerda
    while (game->tiles_by_color[upper_color][left_color][i] != NULL) {
        RotatedTile* rtile = game->tiles_by_color[upper_color][left_color][i];
        Tile* tile = rtile->tile;
        i++;
        if (tile->set) continue;
        tile->set = 1;
        tile->rotation = rtile->rotation;
        if ((x < game->size - 1 && y < game->size - 1) || valid_move(game, tile, x, y)) {
            game->bstate[x][y] = tile;
            // Solução encontrada
            if (index == tile_count - 1) {
                return 1;
            }
            int result = play(game, index + 1);
            if (result == 1 || result == -1) return result;
            game->bstate[x][y] = NULL;
        }
        tile->set = 0;
    }
    //no solution was found
    return 0;
}

void master_process(int workers) {
    double start = MPI_Wtime();

    Board* board = create_board();
    int tiles_count = board->size * board->size;

    int depth = board->size * 2;
    if (depth > tiles_count / 2) depth = tiles_count / 2;

    // Envia dados básicos a todos os processos
    MPI_Bcast(&board->size, 1, MPI_INT, 0, MPI_COMM_WORLD);
    MPI_Bcast(&board->colors, 1, MPI_INT, 0, MPI_COMM_WORLD);
    MPI_Bcast(&depth, 1, MPI_INT, 0, MPI_COMM_WORLD);

    // Envia lista de peças para workers
    // Resolve Tile** para ser enviado pelo MPI
    Tile* tiles = malloc(tiles_count * sizeof(Tile));
    for (int i = 0; i < tiles_count; i++) {
        tiles[i] = *board->tiles[i];
    }
    MPI_Bcast(tiles, tiles_count, mpi_tile, 0, MPI_COMM_WORLD);

    // Fixa a primeira peça para diminuir espaço de busca
    int corner_id = find_corner(board->tiles, tiles_count);
    Tile* first_corner = board->tiles[corner_id];
    while (!(get_tile_color(first_corner, 0) == 0 && get_tile_color(first_corner, 3) == 0)) {
        first_corner->rotation++;
    }
    board->bstate[0][0] = first_corner;
    first_corner->set = 1;

    // Inicia solução parcial
    // 0: Todas as combinações foram geradas
    // -1: Solução encontrada durante exploração de partial_play
    int result = partial_play(board, 1, depth);
    
    // Assume que o problema possui solução
    solution_found = 1;
    Tile* solution = malloc(tiles_count * sizeof(Tile));
    MPI_Recv(solution, tiles_count, mpi_tile, MPI_ANY_SOURCE, SOLUTION, MPI_COMM_WORLD, MPI_STATUS_IGNORE);

    // Sinal de término
    for (int i = 1; i <= workers; i++) {
        MPI_Send(NULL, 0, MPI_INT, i, OVER, MPI_COMM_WORLD);
    }

    double end;

    if (solution_found) {
        end = MPI_Wtime();

        for (int i = 0; i < tiles_count; i++) {
            printf("%d %d", solution[i].id, solution[i].rotation);
            if (i < tiles_count - 1) printf("\n");
        }
        free(solution);
    } else {
        end = MPI_Wtime();
    }

    if (TIME) printf("%f\n", end - start);

    MPI_Type_free(&mpi_tile);
    free(tiles);
    free_board(board);
}

int take_work(Board* board, Tile* base_tiles, Tile* partial_tiles, int depth) {
    int board_size = board->size;
    MPI_Status status;
    MPI_Sendrecv(NULL, 0, MPI_INT, 0, REQUEST, partial_tiles, depth, mpi_tile, 0, MPI_ANY_TAG, MPI_COMM_WORLD, &status);
    if (status.MPI_TAG == OVER) {
        return -1; // Flag para para o processo parar de receber novas requisições
    }
    int tiles_count = board_size * board_size;

    // Copia as peças recebidas para o tabuleiro atual
    for (int i = 0; i < depth; i++) {
        int x = i / board->size;
        int y = i % board->size;
        base_tiles[partial_tiles[i].id].rotation = partial_tiles[i].rotation;
        base_tiles[partial_tiles[i].id].set = 1;
        board->bstate[x][y] = board->tiles[partial_tiles[i].id];
    }

    return play(board, depth);
}

void worker_process(int rank) {
    // Recebe informação básicas do processo mestre
    int board_size, tiles_count, colors, depth;
    MPI_Bcast(&board_size, 1, MPI_INT, 0, MPI_COMM_WORLD);
    MPI_Bcast(&colors, 1, MPI_INT, 0, MPI_COMM_WORLD);
    MPI_Bcast(&depth, 1, MPI_INT, 0, MPI_COMM_WORLD);
    tiles_count = board_size * board_size;

    // Recebe lista de peças
    Tile* tiles = malloc(tiles_count * sizeof(Tile));
    MPI_Bcast(tiles, tiles_count, mpi_tile, 0, MPI_COMM_WORLD);

    Tile* base_tiles = malloc(tiles_count * sizeof(Tile));
    Board* board = create_empty_board(board_size, colors);
    Tile* partial_tiles = malloc(depth * sizeof(Tile));

    memcpy(base_tiles, tiles, tiles_count * sizeof(Tile));
    for (int i = 0; i < tiles_count; i++) {
        board->tiles[i] = &base_tiles[i];
    }

    organize_colors(board);

    MPI_Status status;
    while (1) {
        // Reseta peças
        memcpy(base_tiles, tiles, tiles_count * sizeof(Tile));
        // Requisita trabalho
        int result = take_work(board, base_tiles, partial_tiles, depth);
        // Solução encontrada
        if (result == 1) {
            int solution_already_found = 0;
            MPI_Iprobe(0, OVER, MPI_COMM_WORLD, &solution_already_found, MPI_STATUS_IGNORE);
            if (solution_already_found) break;
            int found = 1;
            // Avisa o processo mestre sobre a solução
            MPI_Send(&found, 1, MPI_INT, 0, SOLUTION_FOUND, MPI_COMM_WORLD);

            Tile* solution = malloc(tiles_count * sizeof(Tile));
            for (int i = 0; i < tiles_count; i++) {
                int x = i / board_size;
                int y = i % board_size;
                solution[i] = *board->bstate[x][y];
            }
            // Envia a solução
            MPI_Send(solution, tiles_count, mpi_tile, 0, SOLUTION, MPI_COMM_WORLD);
            free(solution);
            break;
        } else if (result == -1) { // Outro processo encontrou uma solução
            break;
        }
    }

    free_worker_board(board);
    free(base_tiles);
    free(partial_tiles);
    free(tiles);
    MPI_Type_free(&mpi_tile);
}

Tile* create_tile(int colors[4], int id) {
    Tile* tile = malloc(sizeof(Tile));
    memcpy(tile->colors, colors, 4 * sizeof(int));
    tile->rotation = 0;
    tile->id = id;
    tile->set = 0;
    return tile;
}

Board* create_board() {
    Board* board = malloc(sizeof(Board));

    int size, colors;
    fscanf(stdin, "%d %d\n", &size, &colors);

    int tiles_count = size * size;

    board->size = size;
    board->colors = colors;
    board->tiles = malloc(size * size * sizeof(Tile*));
    board->bstate = malloc(board->size * sizeof(Tile**));
    for (int i = 0; i < board->size; i++) {
        board->bstate[i] = malloc(board->size * sizeof(Tile*));
    }

    int tile_colors[4];
    int* color_pairs = calloc(colors + 1, sizeof(int));
    for (int i = 0; i < size * size; i++) {
        fscanf(stdin, "%d %d %d %d\n", &tile_colors[0], &tile_colors[1], &tile_colors[2], &tile_colors[3]);
        for (int j = 0; j < 4; j++) {
            color_pairs[tile_colors[j]]++;
        }
        board->tiles[i] = create_tile(tile_colors, i);
    }

    organize_colors(board);

    // Verifica se um número par de cores é disponível no conjunto de peças
    for (int i = 0; i < colors; i++) {
        if (color_pairs[i] % 2 != 0) {
            fprintf(stderr, "Jogo sem solução\n");
        }
    }

    free(color_pairs);
    return board;
}

// Cria tabuleiro para ser utilizado por processos trabalhadores
Board* create_empty_board(int size, int colors) {
    Board* board = malloc(sizeof(Board));

    int tiles_count = size * size;

    board->size = size;
    board->colors = colors;
    board->tiles = malloc(size * size * sizeof(Tile*));
    board->bstate = malloc(board->size * sizeof(Tile**));
    for (int i = 0; i < board->size; i++) {
        board->bstate[i] = malloc(board->size * sizeof(Tile*));
    }

    return board;
}

RotatedTile* fix_tile_rotation(Tile* tile, int rotation) {
    RotatedTile* rtile = malloc(sizeof(RotatedTile));
    rtile->tile = tile;
    rtile->rotation = rotation;
    return rtile;
}

// Organiza as cores em vetores
// Necessita de uma Board com tiles preenchidos
void organize_colors(Board* board) {
    int tiles_count = board->size * board->size;
    int colors = board->colors;

    // Aloca matriz 3d para guardar peças dividas em grupos de acordo com a configuração
    // da ponta superior esquerda (direções 0 e 3)
    RotatedTile**** upper_left_corner = malloc((colors + 1) * sizeof(RotatedTile***));
    for (int i = 0; i <= colors; i++) {
        upper_left_corner[i] = malloc((colors + 1) * sizeof(RotatedTile**));
        for (int j = 0; j <= colors; j++) {
            upper_left_corner[i][j] = malloc(tiles_count * 4 * sizeof(RotatedTile*));
        }
    }

    // Guarda índices dos elementos de upper_left_corner
    // append improvisado
    int** corner_index = malloc((colors + 1) * sizeof(int*));
    for (int i = 0; i <= colors; i++) {
        corner_index[i] = calloc((colors + 1), sizeof(int));
    }

    // Organiza as peças de acordo com a cor superior e a da esquerda
    // upper_left_corner[upper] contem todas as peças com a cor superior upper
    // upper_left_corner[upper][left] contém todas as peças com cor superior upper e cor da esquerda left
    int upper_color, left_color, previous_rotation;
    for (int i = 0; i < tiles_count; i++) {
        Tile* tile = board->tiles[i];
        previous_rotation = tile->rotation;
        for (int rotation = 0; rotation < 4; rotation++) {
            tile->rotation = rotation;
            upper_color = get_tile_color(tile, 0);
            left_color = get_tile_color(tile, 3);
            // Guarda peça com uma rotação específica
            upper_left_corner[upper_color][left_color][corner_index[upper_color][left_color]] = fix_tile_rotation(tile, rotation);
            corner_index[upper_color][left_color]++;
        }
        tile->rotation = previous_rotation;
    }

    int k;
    // Coloca uma flag null para para iteração
    for (int i = 0; i <= colors; i++) {
        for (int j = 0; j <= colors; j++) {
            k = corner_index[i][j];  
            upper_left_corner[i][j][k] = NULL;
        }
    }
    
    board->tiles_by_color = upper_left_corner;
    free(corner_index);
}

void free_board(Board* board) {
    int i;
    for (i = 0; i < board->size * board->size; i++) {
        free(board->tiles[i]);
    }
    free(board->tiles);
    for (i = 0; i < board->size; i++) {
        free(board->bstate[i]);
    }
    for (int i = 0; i <= board->colors; i++) {
        for (int j = 0; j <= board->colors; j++) {
            for (int k = 0; k < board->size * board->size * 4 && board->tiles_by_color[i][j][k] != NULL; k++) {
                free(board->tiles_by_color[i][j][k]);
            }   
            free(board->tiles_by_color[i][j]);
        }
        free(board->tiles_by_color[i]);
    }
    free(board->tiles_by_color);
    free(board->bstate);
    free(board);
}

void free_worker_board(Board* board) {
    int i;
    free(board->tiles);
    for (i = 0; i < board->size; i++) {
        free(board->bstate[i]);
    }
    for (int i = 0; i <= board->colors; i++) {
        for (int j = 0; j <= board->colors; j++) {
            for (int k = 0; k < board->size * board->size * 4 && board->tiles_by_color[i][j][k] != NULL; k++) {
                free(board->tiles_by_color[i][j][k]);
            }   
            free(board->tiles_by_color[i][j]);
        }
        free(board->tiles_by_color[i]);
    }
    free(board->tiles_by_color);
    free(board->bstate);
    free(board);
}

// Checa a validade de uma peça numa posição
// Checa apenas as bordas direita e inferior já que as outras posições são checadas por outro mecanismo
int valid_move(Board* board, Tile* tile, int i, int j) {
    if ((i == board->size - 1 && get_tile_color(tile, 2) != 0) ||
        (j == board->size - 1 && get_tile_color(tile, 1) != 0)
    ) return 0;

    // Movimento válido
    return 1;
}

// Retorna a cor de uma peça na direção desejada de acordo com a rotação atual da peça
// direction: 0: cima, 1: direita, 2: baixo, 3: esquerda
int get_tile_color(Tile* tile, int direction) {
    return tile->colors[(4 - tile->rotation + direction) % 4];
}

// Cria um tipo MPI de Tile para ser enviado entre processos
void tile_mpialize(MPI_Datatype *mpi_tile) {
    int blocklengths[4] = {4, 1, 1, 1};
    MPI_Aint displacements[4];
    MPI_Datatype types[4] = {MPI_INT, MPI_INT, MPI_INT, MPI_INT};
    MPI_Aint base;
    Tile tile_base;
    memset(&tile_base, 0, sizeof(Tile));
    MPI_Get_address(&tile_base, &base);
    MPI_Get_address(&tile_base.colors, &displacements[0]);
    MPI_Get_address(&tile_base.rotation, &displacements[1]);
    MPI_Get_address(&tile_base.set, &displacements[2]);
    MPI_Get_address(&tile_base.id, &displacements[3]);

    for (int i = 0; i < 4; i++) {
        displacements[i] -= base;
    }

    MPI_Type_create_struct(4, blocklengths, displacements, types, mpi_tile);
    MPI_Type_commit(mpi_tile);
}

// Encontra e retorna o indice da primeira peça de canto
int find_corner(Tile** tiles, int size) {
    for (int i = 0; i < size; i++) {
        int grey_count = 0;
        for (int j = 0; j < 4; j++) {
            if (tiles[i]->colors[j] == 0) {
                grey_count += 1;
            }
        }
        if (grey_count == 2) {
            return i;
        }
    }
    return -1;
}
