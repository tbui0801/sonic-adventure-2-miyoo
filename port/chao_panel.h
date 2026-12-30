/* what the garden's sources call of port/chao_panel.c */
struct task;
struct chao_parameters;
void chao_panel_start(void);
void chao_panel_textures(void);
void chao_panel_show(struct task *chao);
void chao_panel_feed(struct task *chao, int kind);
void chao_panel_bite(struct task *chao);
void chao_panel_chao_fruit(struct task *chao);
void chao_panel_evolve(struct chao_parameters *p, int form);
void chao_panel_hatch(struct chao_parameters *born, const struct chao_parameters *egg);
void chao_panel_breed(struct task *one, struct task *other, struct task *egg);
void chao_panel_colors(void);
int chao_panel_growth(int points);
int chao_panel_ageless(void);
