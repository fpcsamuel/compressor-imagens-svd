/*
 * gui.c - Interface GTK3 para demonstração de compressão de imagens por SVD.
 * Abre imagens, converte para tons de cinza, reconstrói com k valores singulares
 * e permite comparar e salvar o resultado.
 */
#define COMPRIMIR_LIB
#pragma GCC diagnostic ignored "-Wunused-function"
#include "comprimir.c"

#include <gtk/gtk.h>
#include <sys/stat.h>

#define PREVIEW_MAX_W 480
#define PREVIEW_MAX_H 420

typedef struct {
    GtkWidget *janela;
    GtkWidget *img_orig, *img_novo;
    GtkWidget *rot_orig, *rot_novo;
    GtkWidget *spin_k, *chk_zoom;
    GtkWidget *btn_abrir, *btn_comprimir, *btn_salvar;
    GtkWidget *info;
    GdkPixbuf *pix_orig, *pix_novo;
    Img img;
    size_t tam_orig;
    char *caminho;
    Resultado res;
} App;

static void mostrar_erro(App *a, const char *msg)
{
    GtkWidget *d=gtk_message_dialog_new(GTK_WINDOW(a->janela), GTK_DIALOG_MODAL,
        GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", msg);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static int pixbuf_para_img(GdkPixbuf *pb, Img *im)
{
    int w=gdk_pixbuf_get_width(pb), h=gdk_pixbuf_get_height(pb);
    int nc=gdk_pixbuf_get_n_channels(pb), rs=gdk_pixbuf_get_rowstride(pb);
    int alpha=gdk_pixbuf_get_has_alpha(pb);
    const guchar *px=gdk_pixbuf_get_pixels(pb);
    if (w<=0 || h<=0 || nc<3 || gdk_pixbuf_get_bits_per_sample(pb)!=8) return 0;
    im->w=w; im->h=h;
    im->rgb=xmalloc((size_t)w*h*3);
    for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
        const guchar *p=px+(size_t)y*rs+(size_t)x*nc;
        guchar *o=im->rgb+((size_t)y*w+x)*3;
        for (int c=0;c<3;c++)
            o[c]=alpha ? (guchar)((p[c]*p[3]+255*(255-p[3]))/255) : p[c];
    }
    return 1;
}

static GdkPixbuf *criar_pixbuf_cinza(const Resultado *r)
{
    GdkPixbuf *pb=gdk_pixbuf_new(GDK_COLORSPACE_RGB,FALSE,8,r->w,r->h);
    if (!pb) return NULL;
    int rs=gdk_pixbuf_get_rowstride(pb);
    guchar *px=gdk_pixbuf_get_pixels(pb);
    for (int y=0;y<r->h;y++) for (int x=0;x<r->w;x++) {
        guchar v=r->cinza[(size_t)y*r->w+x];
        guchar *p=px+(size_t)y*rs+(size_t)x*3;
        p[0]=p[1]=p[2]=v;
    }
    return pb;
}

static void atualizar_previews(App *a)
{
    GdkPixbuf *src[2]={a->pix_orig,a->pix_novo};
    GtkWidget *dst[2]={a->img_orig,a->img_novo};
    gboolean real=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->chk_zoom));
    for (int i=0;i<2;i++) {
        if (!src[i]) { gtk_image_clear(GTK_IMAGE(dst[i])); continue; }
        if (real) gtk_image_set_from_pixbuf(GTK_IMAGE(dst[i]),src[i]);
        else {
            int w=gdk_pixbuf_get_width(src[i]), h=gdk_pixbuf_get_height(src[i]);
            double f=fmin((double)PREVIEW_MAX_W/w,(double)PREVIEW_MAX_H/h);
            if (f>1.0) f=1.0;
            GdkPixbuf *p=gdk_pixbuf_scale_simple(src[i],
                (int)fmax(1,w*f),(int)fmax(1,h*f),GDK_INTERP_BILINEAR);
            gtk_image_set_from_pixbuf(GTK_IMAGE(dst[i]),p);
            g_object_unref(p);
        }
    }
}

static void carregar_arquivo(App *a,const char *fn)
{
    GError *err=NULL;
    GdkPixbuf *pb=gdk_pixbuf_new_from_file(fn,&err);
    if (!pb) {
        mostrar_erro(a,err?err->message:"Não foi possível abrir a imagem.");
        if (err) g_error_free(err);
        return;
    }
    GdkPixbuf *rot=gdk_pixbuf_apply_embedded_orientation(pb);
    g_object_unref(pb);
    if (!rot) { mostrar_erro(a,"Falha ao processar a imagem."); return; }
    Img novo={0};
    if (!pixbuf_para_img(rot,&novo)) {
        g_object_unref(rot); mostrar_erro(a,"Formato de pixel não suportado."); return;
    }

    struct stat st;
    size_t tam=stat(fn,&st)==0?(size_t)st.st_size:0;
    free(a->img.rgb);
    g_clear_object(&a->pix_orig);
    g_clear_object(&a->pix_novo);
    free(a->res.cinza);
    memset(&a->res,0,sizeof a->res);
    a->img=novo; a->pix_orig=rot; a->tam_orig=tam;
    g_free(a->caminho); a->caminho=g_strdup(fn);

    int maxk=novo.w<novo.h?novo.w:novo.h;
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(a->spin_k),1,maxk);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->spin_k),maxk<20?maxk:20);

    char tam_txt[32]; tam_humano(tam,tam_txt,sizeof tam_txt);
    char *t=g_strdup_printf("Original — %d×%d, %s",novo.w,novo.h,tam_txt);
    gtk_label_set_text(GTK_LABEL(a->rot_orig),t); g_free(t);
    gtk_label_set_text(GTK_LABEL(a->rot_novo),"Reconstruída por SVD");
    gtk_label_set_text(GTK_LABEL(a->info),"Escolha k e clique em “Reconstruir por SVD”.");
    gtk_widget_set_sensitive(a->btn_comprimir,TRUE);
    gtk_widget_set_sensitive(a->btn_salvar,FALSE);
    atualizar_previews(a);
}

static void on_abrir(GtkButton *b,gpointer dados)
{
    (void)b; App *a=dados;
    GtkWidget *dlg=gtk_file_chooser_dialog_new("Abrir imagem",GTK_WINDOW(a->janela),
        GTK_FILE_CHOOSER_ACTION_OPEN,"_Cancelar",GTK_RESPONSE_CANCEL,
        "_Abrir",GTK_RESPONSE_ACCEPT,NULL);
    GtkFileFilter *f=gtk_file_filter_new();
    gtk_file_filter_set_name(f,"Imagens");
    gtk_file_filter_add_pixbuf_formats(f);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg),f);
    if (gtk_dialog_run(GTK_DIALOG(dlg))==GTK_RESPONSE_ACCEPT) {
        char *fn=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fn) carregar_arquivo(a,fn);
        g_free(fn);
    }
    gtk_widget_destroy(dlg);
}

static void on_comprimir(GtkButton *b,gpointer dados)
{
    (void)b; App *a=dados;
    if (!a->img.rgb) return;
    int k=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->spin_k));
    gtk_widget_set_sensitive(a->btn_abrir,FALSE);
    gtk_widget_set_sensitive(a->btn_comprimir,FALSE);
    gtk_widget_set_sensitive(a->btn_salvar,FALSE);
    gtk_label_set_text(GTK_LABEL(a->info),"Calculando a decomposição SVD…");
    while (gtk_events_pending()) gtk_main_iteration();

    Resultado r={0};
    int ok=comprimir_mem(&a->img,k,&r);
    gtk_widget_set_sensitive(a->btn_abrir,TRUE);
    gtk_widget_set_sensitive(a->btn_comprimir,TRUE);
    if (!ok) {
        gtk_label_set_text(GTK_LABEL(a->info),"Falha ao reconstruir a imagem.");
        mostrar_erro(a,"Não foi possível executar a decomposição SVD.");
        return;
    }

    GdkPixbuf *novo=criar_pixbuf_cinza(&r);
    if (!novo) {
        free(r.cinza); mostrar_erro(a,"Não foi possível criar a imagem reconstruída."); return;
    }
    free(a->res.cinza); a->res=r;
    g_clear_object(&a->pix_novo); a->pix_novo=novo;

    double original=r.dados_orig, comp=r.dados_comp;
    char *rot=g_strdup_printf("Reconstruída — tons de cinza, k=%d",r.k);
    gtk_label_set_text(GTK_LABEL(a->rot_novo),rot); g_free(rot);
    char *txt=g_strdup_printf(
        "SVD: k=%d de %d valores singulares  |  Erro relativo de Frobenius: %.4f (%.2f%%)  |  "
        "Representação estimada: %.0f → %.0f coeficientes (variação de %+.1f%%)",
        r.k,r.max_k,r.erro_relativo,100.0*r.erro_relativo,
        original,comp,r.reducao_percentual);
    gtk_label_set_text(GTK_LABEL(a->info),txt); g_free(txt);
    gtk_widget_set_sensitive(a->btn_salvar,TRUE);
    atualizar_previews(a);
}

static void on_salvar(GtkButton *b,gpointer dados)
{
    (void)b; App *a=dados;
    if (!a->pix_novo) return;
    GtkWidget *dlg=gtk_file_chooser_dialog_new("Salvar imagem reconstruída",
        GTK_WINDOW(a->janela),GTK_FILE_CHOOSER_ACTION_SAVE,
        "_Cancelar",GTK_RESPONSE_CANCEL,"_Salvar",GTK_RESPONSE_ACCEPT,NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg),TRUE);
    char *base=g_path_get_basename(a->caminho?a->caminho:"imagem");
    char *ponto=strrchr(base,'.'); if (ponto) *ponto='\0';
    char *nome=g_strdup_printf("%s_svd.png",base);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg),nome);
    g_free(nome); g_free(base);
    if (gtk_dialog_run(GTK_DIALOG(dlg))==GTK_RESPONSE_ACCEPT) {
        char *fn=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        GError *err=NULL;
        if (fn && !gdk_pixbuf_save(a->pix_novo,fn,"png",&err,NULL)) {
            mostrar_erro(a,err?err->message:"Não foi possível salvar.");
            if (err) g_error_free(err);
        } else if (fn) {
            struct stat st_saida;
            char peso_saida[32], peso_original[32];
            if (stat(fn,&st_saida)==0) {
                tam_humano((size_t)st_saida.st_size,peso_saida,sizeof peso_saida);
                tam_humano(a->tam_orig,peso_original,sizeof peso_original);
                double variacao=a->tam_orig>0
                    ? 100.0*((double)st_saida.st_size-(double)a->tam_orig)/(double)a->tam_orig
                    : 0.0;
                char *t=g_strdup_printf(
                    "PNG reconstruído salvo: %s | Arquivo original: %s | "
                    "Variação do tamanho do arquivo: %+.1f%%",
                    peso_saida,peso_original,variacao);
                gtk_label_set_text(GTK_LABEL(a->info),t); g_free(t);
            } else {
                char *t=g_strdup_printf("Imagem salva em %s (não foi possível medir o tamanho).",fn);
                gtk_label_set_text(GTK_LABEL(a->info),t); g_free(t);
            }
        }
        g_free(fn);
    }
    gtk_widget_destroy(dlg);
}

static void on_toggle_zoom(GtkToggleButton *t,gpointer dados)
{
    (void)t; atualizar_previews(dados);
}

static GtkWidget *criar_painel_preview(const char *titulo,GtkWidget **rotulo,GtkWidget **imagem)
{
    GtkWidget *caixa=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    *rotulo=gtk_label_new(titulo); gtk_label_set_xalign(GTK_LABEL(*rotulo),0.0f);
    *imagem=gtk_image_new();
    GtkWidget *sw=gtk_scrolled_window_new(NULL,NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sw,TRUE); gtk_widget_set_hexpand(sw,TRUE);
    gtk_container_add(GTK_CONTAINER(sw),*imagem);
    gtk_box_pack_start(GTK_BOX(caixa),*rotulo,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(caixa),sw,TRUE,TRUE,0);
    return caixa;
}

int main(int argc,char **argv)
{
    gtk_init(&argc,&argv);
    App a; memset(&a,0,sizeof a);
    a.janela=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(a.janela),"Compressor de Imagens — SVD");
    gtk_window_set_default_size(GTK_WINDOW(a.janela),1040,660);
    g_signal_connect(a.janela,"destroy",G_CALLBACK(gtk_main_quit),NULL);

    GtkWidget *vbox=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
    gtk_container_set_border_width(GTK_CONTAINER(vbox),10);
    gtk_container_add(GTK_CONTAINER(a.janela),vbox);

    GtkWidget *barra=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    a.btn_abrir=gtk_button_new_with_label("Abrir imagem…");
    a.btn_comprimir=gtk_button_new_with_label("Reconstruir por SVD");
    a.btn_salvar=gtk_button_new_with_label("Salvar PNG…");
    gtk_box_pack_start(GTK_BOX(barra),a.btn_abrir,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(barra),a.btn_comprimir,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(barra),a.btn_salvar,FALSE,FALSE,0);
    gtk_widget_set_sensitive(a.btn_comprimir,FALSE);
    gtk_widget_set_sensitive(a.btn_salvar,FALSE);
    gtk_box_pack_start(GTK_BOX(vbox),barra,FALSE,FALSE,0);

    GtkWidget *ctrl=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(ctrl),12);
    gtk_grid_set_row_spacing(GTK_GRID(ctrl),6);
    GtkWidget *rot_k=gtk_label_new("Número de valores singulares (k):");
    gtk_label_set_xalign(GTK_LABEL(rot_k),0.0f);
    a.spin_k=gtk_spin_button_new_with_range(1,100,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a.spin_k),20);
    a.chk_zoom=gtk_check_button_new_with_label("Ver em tamanho real (100%)");
    gtk_grid_attach(GTK_GRID(ctrl),rot_k,0,0,1,1);
    gtk_grid_attach(GTK_GRID(ctrl),a.spin_k,1,0,1,1);
    gtk_grid_attach(GTK_GRID(ctrl),a.chk_zoom,2,0,1,1);
    gtk_box_pack_start(GTK_BOX(vbox),ctrl,FALSE,FALSE,0);

    GtkWidget *prev=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10);
    gtk_box_set_homogeneous(GTK_BOX(prev),TRUE);
    gtk_box_pack_start(GTK_BOX(prev),
        criar_painel_preview("Original",&a.rot_orig,&a.img_orig),TRUE,TRUE,0);
    gtk_box_pack_start(GTK_BOX(prev),
        criar_painel_preview("Reconstruída por SVD",&a.rot_novo,&a.img_novo),TRUE,TRUE,0);
    gtk_box_pack_start(GTK_BOX(vbox),prev,TRUE,TRUE,0);

    a.info=gtk_label_new("Clique em “Abrir imagem…” para começar.");
    gtk_label_set_xalign(GTK_LABEL(a.info),0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(a.info),TRUE);
    gtk_box_pack_start(GTK_BOX(vbox),a.info,FALSE,FALSE,0);

    g_signal_connect(a.btn_abrir,"clicked",G_CALLBACK(on_abrir),&a);
    g_signal_connect(a.btn_comprimir,"clicked",G_CALLBACK(on_comprimir),&a);
    g_signal_connect(a.btn_salvar,"clicked",G_CALLBACK(on_salvar),&a);
    g_signal_connect(a.chk_zoom,"toggled",G_CALLBACK(on_toggle_zoom),&a);

    gtk_widget_show_all(a.janela);
    if (argc>1) carregar_arquivo(&a,argv[1]);
    gtk_main();

    free(a.img.rgb); free(a.res.cinza); g_free(a.caminho);
    g_clear_object(&a.pix_orig); g_clear_object(&a.pix_novo);
    return 0;
}
