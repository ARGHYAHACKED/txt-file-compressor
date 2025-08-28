/*
  Simple Huffman compressor/decompressor in C with debug features
  Produces a .huff file containing:
    - 4-byte magic "HUF1"
    - 8-byte original file size (uint64_t)
    - 4-byte tree bit-length (uint32_t)
    - tree bits (packed into bytes)
    - 8-byte compressed bit-length (uint64_t)
    - compressed bits (packed into bytes)

  Tree serialization: Preorder traversal.
   - Write '1' bit then 8-bit character when leaf.
   - Write '0' bit for internal node.

  Usage:
    ./huffman compress input.txt output.huff
    ./huffman decompress input.huff output.txt
    ./huffman debug-compress input.txt output.huff
    ./huffman debug-decompress input.huff output.txt
*/

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define MAGIC "HUF1"
#define MAGIC_SIZE 4

/* Node of Huffman tree */
typedef struct Node {
    unsigned char ch;
    uint64_t freq;
    struct Node *left, *right;
} Node;

/* Min-heap for nodes */
typedef struct MinHeap {
    Node **arr;
    int capacity;
    int size;
} MinHeap;

/* Bit writer/reader */
typedef struct BitWriter {
    FILE *fp;
    unsigned char buffer;
    int bit_count; // number of bits filled in buffer (0..7)
} BitWriter;

typedef struct BitReader {
    FILE *fp;
    unsigned char buffer;
    int bit_count; // bits remaining in buffer (0..7)
    int eof;
} BitReader;

/* Function declarations */
Node* make_node(unsigned char ch, uint64_t freq, Node* l, Node* r);
MinHeap* create_minheap(int capacity);
void mh_push(MinHeap* h, Node* n);
Node* mh_pop(MinHeap* h);
void destroy_tree(Node* root);
Node* build_huffman(uint64_t freq[256]);
void build_codes(Node* root, char* codes[256], char tmp[], int depth);
void free_codes(char* codes[256]);

/* Debug functions */
void print_tree(Node* root, int depth);
void print_codes(char* codes[256]);
void print_frequencies(uint64_t freq[256]);

/* Bit writer/reader functions */
BitWriter* bw_create(FILE *fp);
void bw_write_bit(BitWriter* bw, int bit);
void bw_write_byte(BitWriter* bw, unsigned char b);
void bw_flush(BitWriter* bw);
void bw_destroy(BitWriter* bw);

BitReader* br_create(FILE *fp);
int br_read_bit(BitReader* br);
int br_read_byte(BitReader* br);
void br_destroy(BitReader* br);

/* Tree serialization */
void write_tree_bits(Node* root, BitWriter* bw, uint32_t *out_bits);
Node* read_tree_bits(BitReader* br);

/* Compression / Decompression */
int compress_file(const char* inpath, const char* outpath);
int decompress_file(const char* inpath, const char* outpath);
int debug_compress_file(const char* inpath, const char* outpath);
int debug_decompress_file(const char* inpath, const char* outpath);

/* Utilities */
void error_exit(const char* msg);

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s [compress|decompress|debug-compress|debug-decompress] <input> <output>\n", argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "compress") == 0) {
        return compress_file(argv[2], argv[3]);
    } else if (strcmp(argv[1], "decompress") == 0) {
        return decompress_file(argv[2], argv[3]);
    } else if (strcmp(argv[1], "debug-compress") == 0) {
        return debug_compress_file(argv[2], argv[3]);
    } else if (strcmp(argv[1], "debug-decompress") == 0) {
        return debug_decompress_file(argv[2], argv[3]);
    } else {
        fprintf(stderr, "Unknown command: %s\n", argv[1]);
        return 1;
    }
}

/* ------------------- Implementations --------------------- */

void error_exit(const char* msg) {
    perror(msg);
    exit(1);
}

Node* make_node(unsigned char ch, uint64_t freq, Node* l, Node* r) {
    Node* n = (Node*)malloc(sizeof(Node));
    if (!n) error_exit("malloc");
    n->ch = ch;
    n->freq = freq;
    n->left = l; n->right = r;
    return n;
}

MinHeap* create_minheap(int capacity) {
    MinHeap* h = (MinHeap*)malloc(sizeof(MinHeap));
    h->arr = (Node**)malloc(sizeof(Node*) * capacity);
    h->capacity = capacity;
    h->size = 0;
    return h;
}

void swap_nodes(Node** a, Node** b) {
    Node* t = *a; *a = *b; *b = t;
}

void mh_push(MinHeap* h, Node* n) {
    if (h->size >= h->capacity) {
        h->capacity *= 2;
        h->arr = (Node**)realloc(h->arr, sizeof(Node*) * h->capacity);
    }
    int i = h->size++;
    h->arr[i] = n;
    while (i > 0) {
        int p = (i - 1) / 2;
        if (h->arr[p]->freq <= h->arr[i]->freq) break;
        swap_nodes(&h->arr[p], &h->arr[i]);
        i = p;
    }
}

Node* mh_pop(MinHeap* h) {
    if (h->size == 0) return NULL;
    Node* res = h->arr[0];
    h->arr[0] = h->arr[--h->size];
    int i = 0;
    while (1) {
        int l = 2*i + 1, r = 2*i + 2, smallest = i;
        if (l < h->size && h->arr[l]->freq < h->arr[smallest]->freq) smallest = l;
        if (r < h->size && h->arr[r]->freq < h->arr[smallest]->freq) smallest = r;
        if (smallest == i) break;
        swap_nodes(&h->arr[i], &h->arr[smallest]);
        i = smallest;
    }
    return res;
}

void destroy_tree(Node* root) {
    if (!root) return;
    destroy_tree(root->left);
    destroy_tree(root->right);
    free(root);
}

/* Build Huffman tree from frequencies */
Node* build_huffman(uint64_t freq[256]) {
    MinHeap* h = create_minheap(256);
    for (int i = 0; i < 256; ++i) {
        if (freq[i] > 0) {
            mh_push(h, make_node((unsigned char)i, freq[i], NULL, NULL));
        }
    }
    if (h->size == 0) {
        // empty file or all zero - create a single node for '\0'
        mh_push(h, make_node(0, 1, NULL, NULL));
    }
    if (h->size == 1) {
        // Single character file - create a dummy parent
        Node* single = mh_pop(h);
        Node* root = make_node(0, single->freq, single, NULL);
        free(h->arr);
        free(h);
        return root;
    }
    while (h->size > 1) {
        Node* a = mh_pop(h);
        Node* b = mh_pop(h);
        Node* merged = make_node(0, a->freq + b->freq, a, b);
        mh_push(h, merged);
    }
    Node* root = mh_pop(h);
    free(h->arr);
    free(h);
    return root;
}

/* Build codes by traversing tree */
void build_codes(Node* root, char* codes[256], char tmp[], int depth) {
    if (!root) return;
    if (!root->left && !root->right) {
        if (depth == 0) {
            // Special case: single character, use "0"
            tmp[0] = '0';
            tmp[1] = '\0';
        } else {
            tmp[depth] = '\0';
        }
        codes[root->ch] = strdup(tmp);
        return;
    }
    if (root->left) {
        tmp[depth] = '0';
        build_codes(root->left, codes, tmp, depth+1);
    }
    if (root->right) {
        tmp[depth] = '1';
        build_codes(root->right, codes, tmp, depth+1);
    }
}

void free_codes(char* codes[256]) {
    for (int i = 0; i < 256; ++i) {
        if (codes[i]) free(codes[i]);
    }
}

/* Debug functions */
void print_tree(Node* root, int depth) {
    if (!root) return;
    for (int i = 0; i < depth; i++) printf("  ");
    if (!root->left && !root->right) {
        if (root->ch >= 32 && root->ch <= 126) {
            printf("Leaf: '%c' (ASCII %d)\n", root->ch, root->ch);
        } else {
            printf("Leaf: \\%03o (ASCII %d)\n", root->ch, root->ch);
        }
    } else {
        printf("Internal node\n");
        if (root->left) {
            for (int i = 0; i <= depth; i++) printf("  ");
            printf("Left:\n");
            print_tree(root->left, depth + 2);
        }
        if (root->right) {
            for (int i = 0; i <= depth; i++) printf("  ");
            printf("Right:\n");
            print_tree(root->right, depth + 2);
        }
    }
}

void print_codes(char* codes[256]) {
    printf("Huffman codes:\n");
    for (int i = 0; i < 256; i++) {
        if (codes[i]) {
            if (i >= 32 && i <= 126) {
                printf("'%c' (ASCII %d): %s\n", i, i, codes[i]);
            } else {
                printf("\\%03o (ASCII %d): %s\n", i, i, codes[i]);
            }
        }
    }
}

void print_frequencies(uint64_t freq[256]) {
    printf("Frequency table:\n");
    for (int i = 0; i < 256; i++) {
        if (freq[i] > 0) {
            if (i >= 32 && i <= 126) {
                printf("'%c' (ASCII %d): %llu\n", i, i, (unsigned long long)freq[i]);
            } else {
                printf("\\%03o (ASCII %d): %llu\n", i, i, (unsigned long long)freq[i]);
            }
        }
    }
}

/* BitWriter */
BitWriter* bw_create(FILE *fp) {
    BitWriter* bw = (BitWriter*)malloc(sizeof(BitWriter));
    bw->fp = fp;
    bw->buffer = 0;
    bw->bit_count = 0;
    return bw;
}

void bw_write_bit(BitWriter* bw, int bit) {
    if (bit) bw->buffer |= (1 << (7 - bw->bit_count));
    bw->bit_count++;
    if (bw->bit_count == 8) {
        fputc(bw->buffer, bw->fp);
        bw->buffer = 0;
        bw->bit_count = 0;
    }
}

void bw_write_byte(BitWriter* bw, unsigned char b) {
    for (int i = 0; i < 8; ++i) {
        bw_write_bit(bw, (b >> (7 - i)) & 1);
    }
}

void bw_flush(BitWriter* bw) {
    if (bw->bit_count > 0) {
        fputc(bw->buffer, bw->fp);
        bw->buffer = 0;
        bw->bit_count = 0;
    }
}

void bw_destroy(BitWriter* bw) {
    if (!bw) return;
    bw_flush(bw);
    free(bw);
}

/* BitReader */
BitReader* br_create(FILE *fp) {
    BitReader* br = (BitReader*)malloc(sizeof(BitReader));
    br->fp = fp;
    br->buffer = 0;
    br->bit_count = 0;
    br->eof = 0;
    return br;
}

int br_read_bit(BitReader* br) {
    if (br->bit_count == 0) {
        int c = fgetc(br->fp);
        if (c == EOF) {
            br->eof = 1;
            return -1;
        }
        br->buffer = (unsigned char)c;
        br->bit_count = 8;
    }
    int bit = (br->buffer >> (br->bit_count - 1)) & 1;
    br->bit_count--;
    return bit;
}

int br_read_byte(BitReader* br) {
    int byte = 0;
    for (int i = 0; i < 8; ++i) {
        int b = br_read_bit(br);
        if (b < 0) return -1;
        byte = (byte << 1) | b;
    }
    return byte;
}

void br_destroy(BitReader* br) {
    if (!br) return;
    free(br);
}

/* Serialize tree to bits (preorder). Returns number of bits written via out_bits */
void write_tree_bits(Node* root, BitWriter* bw, uint32_t *out_bits) {
    if (!root) return;
    if (!root->left && !root->right) {
        bw_write_bit(bw, 1);
        (*out_bits)++;
        bw_write_byte(bw, root->ch);
        (*out_bits) += 8;
    } else {
        bw_write_bit(bw, 0);
        (*out_bits)++;
        write_tree_bits(root->left, bw, out_bits);
        write_tree_bits(root->right, bw, out_bits);
    }
}

/* Read tree bits (preorder) and build tree. */
Node* read_tree_bits(BitReader* br) {
    int bit = br_read_bit(br);
    if (bit < 0) return NULL;
    if (bit == 1) {
        int b = br_read_byte(br);
        if (b < 0) return NULL;
        return make_node((unsigned char)b, 0, NULL, NULL);
    } else {
        Node* left = read_tree_bits(br);
        Node* right = read_tree_bits(br);
        return make_node(0, 0, left, right);
    }
}

/* Regular compression implementation */
int compress_file(const char* inpath, const char* outpath) {
    FILE *in = fopen(inpath, "rb");
    if (!in) { perror("fopen input"); return 2; }

    /* Count frequencies */
    uint64_t freq[256] = {0};
    int c;
    uint64_t orig_size = 0;
    while ((c = fgetc(in)) != EOF) {
        freq[(unsigned char)c]++;
        orig_size++;
    }

    /* Build tree and codes */
    Node* root = build_huffman(freq);
    char* codes[256] = {0};
    char tmp[512];
    build_codes(root, codes, tmp, 0);

    /* Prepare output */
    FILE *out = fopen(outpath, "wb");
    if (!out) { perror("fopen output"); fclose(in); destroy_tree(root); free_codes(codes); return 2; }

    /* Write header magic and original size */
    fwrite(MAGIC, 1, MAGIC_SIZE, out);
    fwrite(&orig_size, sizeof(uint64_t), 1, out);

    /* Write tree bits */
    FILE *tmpf = tmpfile();
    BitWriter* tbw = bw_create(tmpf);
    uint32_t tree_bits = 0;
    write_tree_bits(root, tbw, &tree_bits);
    bw_flush(tbw);

    fseek(tmpf, 0, SEEK_END);
    long tree_bytes = ftell(tmpf);
    fseek(tmpf, 0, SEEK_SET);
    unsigned char *tree_buf = (unsigned char*)malloc(tree_bytes ? tree_bytes : 1);
    if (tree_bytes > 0) fread(tree_buf, 1, tree_bytes, tmpf);
    
    fwrite(&tree_bits, sizeof(uint32_t), 1, out);
    if (tree_bytes > 0) fwrite(tree_buf, 1, tree_bytes, out);

    /* Write compressed data bits */
    FILE *tmpc = tmpfile();
    BitWriter* cbw = bw_create(tmpc);

    fseek(in, 0, SEEK_SET);
    while ((c = fgetc(in)) != EOF) {
        unsigned char uc = (unsigned char)c;
        char *code = codes[uc];
        if (!code) {
            fprintf(stderr, "Error: no code for byte %u\n", uc);
            fclose(in); fclose(out); destroy_tree(root); free_codes(codes); return 3;
        }
        for (size_t i = 0; code[i]; ++i) {
            bw_write_bit(cbw, code[i] == '1');
        }
    }
    bw_flush(cbw);
    
    fseek(tmpc, 0, SEEK_END);
    long comp_bytes = ftell(tmpc);
    fseek(tmpc, 0, SEEK_SET);
    unsigned char *comp_buf = (unsigned char*)malloc(comp_bytes ? comp_bytes : 1);
    if (comp_bytes > 0) fread(comp_buf, 1, comp_bytes, tmpc);
    
    uint64_t exact_comp_bits = 0;
    for (int i = 0; i < 256; ++i) 
        if (freq[i] && codes[i]) 
            exact_comp_bits += (uint64_t)strlen(codes[i]) * freq[i];

    fwrite(&exact_comp_bits, sizeof(uint64_t), 1, out);
    if (comp_bytes > 0) fwrite(comp_buf, 1, comp_bytes, out);

    /* Cleanup */
    free(tree_buf);
    free(comp_buf);
    bw_destroy(tbw);
    bw_destroy(cbw);
    fclose(tmpf);
    fclose(tmpc);
    fclose(in);
    fclose(out);
    destroy_tree(root);
    free_codes(codes);

    printf("Compressed '%s' -> '%s' (original %llu bytes, compressed bits %llu)\n",
        inpath, outpath, (unsigned long long)orig_size, (unsigned long long)exact_comp_bits);
    return 0;
}

/* Debug compression with detailed output */
int debug_compress_file(const char* inpath, const char* outpath) {
    FILE *in = fopen(inpath, "rb");
    if (!in) { perror("fopen input"); return 2; }

    printf("=== DEBUG COMPRESSION ===\n");
    printf("Input file: %s\n", inpath);
    printf("Output file: %s\n", outpath);

    /* Count frequencies */
    uint64_t freq[256] = {0};
    int c;
    uint64_t orig_size = 0;
    printf("\nReading input file...\n");
    while ((c = fgetc(in)) != EOF) {
        freq[(unsigned char)c]++;
        orig_size++;
        if (c >= 32 && c <= 126) {
            printf("Read character: '%c' (ASCII %d)\n", c, c);
        } else {
            printf("Read character: \\%03o (ASCII %d)\n", c, c);
        }
    }
    printf("Total characters read: %llu\n", (unsigned long long)orig_size);

    printf("\n");
    print_frequencies(freq);

    /* Build tree and codes */
    printf("\nBuilding Huffman tree...\n");
    Node* root = build_huffman(freq);
    printf("\nHuffman tree structure:\n");
    print_tree(root, 0);

    char* codes[256] = {0};
    char tmp[512];
    build_codes(root, codes, tmp, 0);
    printf("\n");
    print_codes(codes);

    /* Continue with normal compression process */
    fclose(in);
    destroy_tree(root);
    free_codes(codes);
    return compress_file(inpath, outpath);
}

/* Regular decompression */
int decompress_file(const char* inpath, const char* outpath) {
    FILE *in = fopen(inpath, "rb");
    if (!in) { perror("fopen input"); return 2; }
    
    /* Read magic */
    char magic[MAGIC_SIZE];
    if (fread(magic, 1, MAGIC_SIZE, in) != MAGIC_SIZE) { 
        fprintf(stderr, "Invalid input file\n"); 
        fclose(in); 
        return 3; 
    }
    if (memcmp(magic, MAGIC, MAGIC_SIZE) != 0) { 
        fprintf(stderr, "Bad magic, not a .huff file\n"); 
        fclose(in); 
        return 3; 
    }

    uint64_t orig_size = 0;
    fread(&orig_size, sizeof(uint64_t), 1, in);

    uint32_t tree_bits = 0;
    if (fread(&tree_bits, sizeof(uint32_t), 1, in) != 1) { 
        fprintf(stderr, "Truncated file (tree length)\n"); 
        fclose(in); 
        return 3; 
    }

    uint32_t tree_bytes = (tree_bits + 7) / 8;
    unsigned char *tree_buf = (unsigned char*)malloc(tree_bytes ? tree_bytes : 1);
    if (tree_bytes > 0) {
        if (fread(tree_buf, 1, tree_bytes, in) != tree_bytes) { 
            fprintf(stderr, "Truncated file (tree data)\n"); 
            free(tree_buf); 
            fclose(in); 
            return 3; 
        }
    }

    FILE *tmpf = tmpfile();
    if (tree_bytes > 0) fwrite(tree_buf, 1, tree_bytes, tmpf);
    free(tree_buf);
    fseek(tmpf, 0, SEEK_SET);
    BitReader* tbr = br_create(tmpf);
    Node* root = read_tree_bits(tbr);
    br_destroy(tbr);
    fclose(tmpf);
    if (!root) { 
        fprintf(stderr, "Failed to rebuild tree\n"); 
        fclose(in); 
        return 4; 
    }

    uint64_t comp_bits = 0;
    if (fread(&comp_bits, sizeof(uint64_t), 1, in) != 1) { 
        fprintf(stderr, "Truncated file (comp bits)\n"); 
        destroy_tree(root); 
        fclose(in); 
        return 3; 
    }
    
    uint64_t comp_bytes = (comp_bits + 7) / 8;
    unsigned char *comp_buf = (unsigned char*)malloc(comp_bytes ? comp_bytes : 1);
    if (comp_bytes > 0) {
        if (fread(comp_buf, 1, comp_bytes, in) != comp_bytes) { 
            fprintf(stderr, "Truncated file (comp data)\n"); 
            free(comp_buf); 
            destroy_tree(root); 
            fclose(in); 
            return 3; 
        }
    }

    FILE *tmpc = tmpfile();
    if (comp_bytes > 0) fwrite(comp_buf, 1, comp_bytes, tmpc);
    free(comp_buf);
    fseek(tmpc, 0, SEEK_SET);
    BitReader* cbr = br_create(tmpc);

    FILE *out = fopen(outpath, "wb");
    if (!out) { 
        perror("fopen output"); 
        destroy_tree(root); 
        br_destroy(cbr); 
        fclose(tmpc); 
        fclose(in); 
        return 2; 
    }

    uint64_t bits_read = 0;
    uint64_t chars_written = 0;
    Node* cur = root;
    
    while (bits_read < comp_bits && chars_written < orig_size) {
        int b = br_read_bit(cbr);
        if (b < 0) break;
        bits_read++;
        
        if (b == 0) {
            if (cur->left) cur = cur->left;
        } else {
            if (cur->right) cur = cur->right;
        }
        
        if (!cur->left && !cur->right) {
            fputc(cur->ch, out);
            chars_written++;
            cur = root;
        }
    }

    fclose(out);
    br_destroy(cbr);
    fclose(tmpc);
    destroy_tree(root);
    fclose(in);

    printf("Decompressed '%s' -> '%s' (original %llu bytes)\n", 
        inpath, outpath, (unsigned long long)orig_size);
    return 0;
}

/* Debug decompression with detailed output */
int debug_decompress_file(const char* inpath, const char* outpath) {
    FILE *in = fopen(inpath, "rb");
    if (!in) { perror("fopen input"); return 2; }
    
    printf("=== DEBUG DECOMPRESSION ===\n");
    printf("Input file: %s\n", inpath);
    printf("Output file: %s\n", outpath);
    
    /* Read magic */
    char magic[MAGIC_SIZE];
    if (fread(magic, 1, MAGIC_SIZE, in) != MAGIC_SIZE) { 
        fprintf(stderr, "Invalid input file\n"); 
        fclose(in); 
        return 3; 
    }
    if (memcmp(magic, MAGIC, MAGIC_SIZE) != 0) { 
        fprintf(stderr, "Bad magic, not a .huff file\n"); 
        fclose(in); 
        return 3; 
    }
    printf("Magic bytes verified: %.4s\n", magic);

    uint64_t orig_size = 0;
    fread(&orig_size, sizeof(uint64_t), 1, in);
    printf("Original size: %llu bytes\n", (unsigned long long)orig_size);

    uint32_t tree_bits = 0;
    if (fread(&tree_bits, sizeof(uint32_t), 1, in) != 1) { 
        fprintf(stderr, "Truncated file (tree length)\n"); 
        fclose(in); 
        return 3; 
    }
    printf("Tree bits: %u\n", tree_bits);

    uint32_t tree_bytes = (tree_bits + 7) / 8;
    printf("Tree bytes to read: %u\n", tree_bytes);
    
    unsigned char *tree_buf = (unsigned char*)malloc(tree_bytes ? tree_bytes : 1);
    if (tree_bytes > 0) {
        if (fread(tree_buf, 1, tree_bytes, in) != tree_bytes) { 
            fprintf(stderr, "Truncated file (tree data)\n"); 
            free(tree_buf); 
            fclose(in); 
            return 3; 
        }
    }

    FILE *tmpf = tmpfile();
    if (tree_bytes > 0) fwrite(tree_buf, 1, tree_bytes, tmpf);
    free(tree_buf);
    fseek(tmpf, 0, SEEK_SET);
    BitReader* tbr = br_create(tmpf);
    
    printf("\nReconstructing tree...\n");
    Node* root = read_tree_bits(tbr);
    br_destroy(tbr);
    fclose(tmpf);
    
    if (!root) { 
        fprintf(stderr, "Failed to rebuild tree\n"); 
        fclose(in); 
        return 4; 
    }
    printf("Tree reconstructed successfully!\n");
    printf("\nReconstructed tree structure:\n");
    print_tree(root, 0);

    uint64_t comp_bits = 0;
    if (fread(&comp_bits, sizeof(uint64_t), 1, in) != 1) { 
        fprintf(stderr, "Truncated file (comp bits)\n"); 
        destroy_tree(root); 
        fclose(in); 
        return 3; 
    }
    printf("\nCompressed bits: %llu\n", (unsigned long long)comp_bits);
    
    uint64_t comp_bytes = (comp_bits + 7) / 8;
    printf("Compressed bytes to read: %llu\n", (unsigned long long)comp_bytes);
    
    unsigned char *comp_buf = (unsigned char*)malloc(comp_bytes ? comp_bytes : 1);
    if (comp_bytes > 0) {
        if (fread(comp_buf, 1, comp_bytes, in) != comp_bytes) { 
            fprintf(stderr, "Truncated file (comp data)\n"); 
            free(comp_buf); 
            destroy_tree(root); 
            fclose(in); 
            return 3; 
        }
    }

    FILE *tmpc = tmpfile();
    if (comp_bytes > 0) fwrite(comp_buf, 1, comp_bytes, tmpc);
    free(comp_buf);
    fseek(tmpc, 0, SEEK_SET);
    BitReader* cbr = br_create(tmpc);

    FILE *out = fopen(outpath, "wb");
    if (!out) { 
        perror("fopen output"); 
        destroy_tree(root); 
        br_destroy(cbr); 
        fclose(tmpc); 
        fclose(in); 
        return 2; 
    }

    printf("\nDecoding process:\n");
    uint64_t bits_read = 0;
    uint64_t chars_written = 0;
    Node* cur = root;
    int debug_limit = 50; // Limit debug output to first 50 operations
    
    while (bits_read < comp_bits && chars_written < orig_size) {
        int b = br_read_bit(cbr);
        if (b < 0) {
            printf("EOF encountered during decoding at bit %llu\n", (unsigned long long)bits_read);
            break;
        }
        bits_read++;
        
        if (bits_read <= debug_limit) {
            printf("Bit %llu: %d", (unsigned long long)bits_read, b);
        }
        
        if (b == 0) {
            if (cur->left) {
                cur = cur->left;
                if (bits_read <= debug_limit) printf(" -> go left");
            } else {
                if (bits_read <= debug_limit) printf(" -> ERROR: no left child!");
                fprintf(stderr, "Error: no left child at bit %llu\n", (unsigned long long)bits_read);
                break;
            }
        } else {
            if (cur->right) {
                cur = cur->right;
                if (bits_read <= debug_limit) printf(" -> go right");
            } else {
                if (bits_read <= debug_limit) printf(" -> ERROR: no right child!");
                fprintf(stderr, "Error: no right child at bit %llu\n", (unsigned long long)bits_read);
                break;
            }
        }
        
        if (!cur->left && !cur->right) {
            if (bits_read <= debug_limit) {
                if (cur->ch >= 32 && cur->ch <= 126) {
                    printf(" -> LEAF: output '%c' (ASCII %d)\n", cur->ch, cur->ch);
                } else {
                    printf(" -> LEAF: output \\%03o (ASCII %d)\n", cur->ch, cur->ch);
                }
            }
            fputc(cur->ch, out);
            chars_written++;
            cur = root;
            
            if (chars_written >= orig_size) break;
        } else {
            if (bits_read <= debug_limit) printf("\n");
        }
        
        if (bits_read == debug_limit && comp_bits > debug_limit) {
            printf("... (continuing silently for remaining %llu bits)\n", 
                (unsigned long long)(comp_bits - debug_limit));
        }
    }

    printf("\nDecoding complete!\n");
    printf("Bits read: %llu / %llu\n", (unsigned long long)bits_read, (unsigned long long)comp_bits);
    printf("Characters written: %llu / %llu\n", (unsigned long long)chars_written, (unsigned long long)orig_size);

    fclose(out);
    br_destroy(cbr);
    fclose(tmpc);
    destroy_tree(root);
    fclose(in);

    printf("\nDecompressed '%s' -> '%s' (original %llu bytes)\n", 
        inpath, outpath, (unsigned long long)orig_size);
    return 0;
}