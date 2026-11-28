-- ===========================================================
-- Title		:	usp_AbandonSale
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÆÇ¸Å Æ÷±â
-- ===========================================================
CREATE PROCEDURE dbo.usp_AbandonSale
(
	@SaleID					BIGINT,
	@SaleType				TINYINT,
	@SellerPCID				BIGINT,
	@DeliveryID				BIGINT			OUTPUT,
	@MarketStatementTitle	NVARCHAR(64)	OUTPUT,
	@MarketStatementBody	NVARCHAR(512)	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SELECT	@DeliveryID				= 0,
			@MarketStatementTitle	= NULL,
			@MarketStatementBody	= NULL;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1,
			@ERR_EXISTS_BID		INT = 2;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@SaleType, 0) = 0
				OR	ISNULL(@SellerPCID, -1) <= 0	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, saleType:%d, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SaleType, @SellerPCID);
		
		IF	(@SaleType = 1)	BEGIN		-- °æ¸Å
			IF	EXISTS (	
							SELECT	1
							FROM	dbo.Bid
							WHERE	SaleID		= @SaleID
							AND		BidStatus	= 2		-- ÀÔÂû Áß
						)
				RAISERROR(N'exists bid, saleId:0x%I64X', 16, @ERR_EXISTS_BID, @SaleID);
		END
		
		DECLARE	@saleData	TABLE
		(
			SellerPawnID	BIGINT			NOT NULL,
			SellerWID		SMALLINT		NOT NULL,
			SellerName		NVARCHAR(32)	NOT NULL
		);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@currentTime	DATETIME	= GETDATE();
			
			UPDATE	dbo.Sale
			SET		SaleStatus				= 6,	-- ÆÇ¸Å Æ÷±â
					LastStatusUpdateTime	= @currentTime
			OUTPUT	DELETED.PawnID,
					DELETED.SellerWID,
					DELETED.SellerName
			INTO	@saleData
			WHERE	SaleID		= @SaleID
			AND		SaleType	= @SaleType
			AND		SellerPCID	= @SellerPCID
			AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such sale, saleId:0x%I64X, saleType:%d, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SaleType, @SellerPCID);
			
			DECLARE	@ret	INT	= @ERR_FAILURE;
			EXEC @ret = dbo.usp_RemoveIndex	@SaleID;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to remove index, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
			
			-- Item
			SET @MarketStatementTitle	= dbo.ufn_GetMarketStatementTitle(	@SaleID	);
			SET @MarketStatementBody	= dbo.ufn_GetMarketStatementBody(	@SaleID, 
																			NULL, 
																			NULL, 
																			NULL, 
																			NULL, 
																			NULL	);
			INSERT INTO dbo.Delivery(
				DeliveryReason,
				SaleID,
				SaleType,
				PawnID,
				PawnOwnerServiceID,
				PawnOwnerWID,
				PawnOwnerPCID,
				PawnOwnerName,
				RecipientWID,
				RecipientPCID,
				RecipientName,
				MarketStatementTitle,
				MarketStatementBody,
				ItemID,
				MoneyAmount,
				JobStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	3,		-- ÆÇ¸Å Æ÷±â
					@SaleID,
					@SaleType,
					-- Pawn Owner
					SellerPawnID,
					@SaleID,
					SellerWID,
					@SellerPCID,
					SellerName,
					-- Recipient
					SellerWID,
					@SellerPCID,
					SellerName,
					@MarketStatementTitle,
					@MarketStatementBody,
					-- Item
					@SaleID,
					NULL,
					1,	-- ¹è¼Û ÁØºñ
					@currentTime,
					@currentTime
			FROM	@saleData;
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to register item delivery, saleId:0x%I64X, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SellerPCID);
			
			SET	@DeliveryID = SCOPE_IDENTITY();
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
