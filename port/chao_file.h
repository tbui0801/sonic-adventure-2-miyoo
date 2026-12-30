/* saves/.chao: the Chao options, and what the Black Market and karate keep. The first four bytes are all of it that the first version had */
#ifndef PORT_CHAO_FILE_H
#define PORT_CHAO_FILE_H
struct chao_file {
    unsigned char mark, faster, ageless, editor; /* mark: 'C' */
    unsigned char beaten, spare; /* karate's ranks won */
    unsigned short sold;         /* a bit for each thing bought of this stock */
    int rings;
    unsigned stock; /* the market's shelves are drawn from it: a stage cleared counts it on */
};
enum { CHAO_RINGS_MOST = 999999 };
#endif
